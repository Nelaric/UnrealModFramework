// Copyright (c) 2026 Nelaric Contributors
// Request-scoped credentials, game-thread REST continuations and terminal delivery.
#include "ModioRequest.h"

#include "Async/Async.h"
#include "HAL/PlatformProperties.h"
#include "HttpModule.h"
#include "Interfaces/IHttpResponse.h"
#include "Misc/Base64.h"
#include "Misc/Paths.h"
#include "PlatformHttp.h"

#if UMF_MODIO_WITH_OSS
#include "Interfaces/OnlineIdentityInterface.h"
#include "OnlineSubsystem.h"
#endif

namespace Mod::Distribution::Modio
{
namespace
{
bool NeedsAccount(EModProviderOperation Operation)
{
	return Operation == EModProviderOperation::Subscribe || Operation == EModProviderOperation::Unsubscribe ||
	       Operation == EModProviderOperation::Subscriptions || Operation == EModProviderOperation::Publish;
}

bool ValidHeaderValue(const FString& Value)
{
	for (TCHAR Character : Value)
	{
		if (Character <= TEXT(' ') || Character > TEXT('~'))
		{
			return false;
		}
	}
	return true;
}
} // namespace

FOperation::FOperation(const FModProviderRequest& InRequest, FProgress InProgress, FComplete InComplete)
    : Request(InRequest), Progress(MoveTemp(InProgress)), Complete(MoveTemp(InComplete))
{
}

bool FOperation::Configure(const FProviderContext& Context)
{
	Provider = Context.Provider;
	AccessToken = Context.AccessToken;
	GameId = Context.GetSetting(TEXT("GameId"));
	BaseUrl = Context.GetSetting(TEXT("BaseUrl"));
	ApiKey = Context.GetSetting(TEXT("ApiKey"));
	Portal = Context.GetSetting(TEXT("Portal"));
	LogoPath = Context.GetSetting(TEXT("LogoPath"));
	Portal.ToLowerInline();
	if (!IsServiceId(GameId) || !ValidHeaderValue(Portal))
	{
		Fail(TEXT("InvalidConfiguration"), TEXT("mod.io requires a positive numeric GameId and a valid portal."));
		return false;
	}

	const FString Live = TEXT("https://g-") + GameId + TEXT(".modapi.io");
	const FString Sandbox = TEXT("https://g-") + GameId + TEXT(".test.mod.io");
	BaseUrl.RemoveFromEnd(TEXT("/"));
	BaseUrl.RemoveFromEnd(TEXT("/v1"));
	// Match the complete authority so credentials cannot reach an arbitrary configured origin.
	if (BaseUrl.IsEmpty() || BaseUrl == Live)
	{
		BaseUrl = Live + TEXT("/v1");
		Website = TEXT("https://mod.io");
	}
	else if (BaseUrl == Sandbox)
	{
		BaseUrl = Sandbox + TEXT("/v1");
		Website = TEXT("https://test.mod.io");
	}
	else
	{
		Fail(TEXT("InvalidConfiguration"), TEXT("BaseUrl must be the official live or test URL for this GameId."));
		return false;
	}
	if (!ValidHeaderValue(AccessToken))
	{
		Fail(TEXT("LoginRequired"), TEXT("The mod.io access token is invalid."), Website + TEXT("/me/access"));
		return false;
	}
	ModsPath = TEXT("/games/") + GameId + TEXT("/mods");
	Platform =
	    PlatformName(Request.Platform.IsEmpty() ? FString(FPlatformProperties::PlatformName()) : Request.Platform);
	if (Platform.IsEmpty())
	{
		Fail(TEXT("UnsupportedPlatform"), TEXT("The requested platform has no mod.io target."));
		return false;
	}
	if (!Request.Listing.ItemId.IsEmpty() && !IsServiceId(Request.Listing.ItemId))
	{
		Fail(TEXT("InvalidItemId"), TEXT("A mod.io mod ID must be a positive decimal integer."));
		return false;
	}
	if ((Request.Operation == EModProviderOperation::Download || Request.Operation == EModProviderOperation::Publish) &&
	    (Request.FilePath.IsEmpty() || FPaths::IsRelative(Request.FilePath)))
	{
		Fail(TEXT("InvalidPath"), TEXT("A full local package path is required."));
		return false;
	}
	return true;
}

void FOperation::Start(const FProviderContext& Context)
{
	if (!Configure(Context))
	{
		return;
	}
	if (AccessToken.IsEmpty() && NeedsAccount(Request.Operation))
	{
		FString LoginMode;
		LoginMode = Context.GetSetting(TEXT("LoginMode"));
		if ((LoginMode.IsEmpty() || LoginMode == TEXT("Auto")) && Portal == TEXT("steam") && !ApiKey.IsEmpty())
		{
			TrySteam(Context.LocalUserIndex);
			return;
		}
		Fail(TEXT("LoginRequired"), TEXT("Sign in to mod.io for this operation."), Website + TEXT("/me/access"));
		return;
	}
	if (AccessToken.IsEmpty() && ApiKey.IsEmpty())
	{
		Fail(TEXT("LoginRequired"), TEXT("Configure a public mod.io ApiKey or provide a signed-in session."),
		     Website + TEXT("/me/access"));
		return;
	}
	Dispatch();
}

void FOperation::TrySteam(int32 LocalUserIndex)
{
#if UMF_MODIO_WITH_OSS
	// Steam has one local account. Never substitute it for another split-screen player or a server session.
	const FName SteamName(TEXT("STEAM"));
	IOnlineSubsystem* Steam = LocalUserIndex == 0 && IOnlineSubsystem::DoesInstanceExist(SteamName)
	                              ? IOnlineSubsystem::Get(SteamName)
	                              : nullptr;
	const IOnlineIdentityPtr Identity = Steam ? Steam->GetIdentityInterface() : nullptr;
	if (!Identity || Identity->GetLoginStatus(LocalUserIndex) != ELoginStatus::LoggedIn)
	{
		Fail(TEXT("LoginRequired"), TEXT("No active Steam account is available."), Website + TEXT("/me/access"));
		return;
	}

	Timer = FTSTicker::GetCoreTicker().AddTicker(TEXT("ModioSteamTicket"), 30.0f,
	                                             [Self = AsShared()](float)
	                                             {
		                                             Self->Timer.Reset();
		                                             Self->Fail(TEXT("LoginRequired"),
		                                                        TEXT("Steam did not return a ticket."),
		                                                        Self->Website + TEXT("/me/access"));
		                                             return false;
	                                             });
	const auto Callback = IOnlineIdentity::FOnGetLinkedAccountAuthTokenCompleteDelegate::CreateLambda(
	    [Weak = TWeakPtr<FOperation>(AsShared())](int32 Index, bool bSuccess, const FExternalAuthToken& Token)
	    {
		    TArray<uint8> Bytes;
		    if (Index == 0 && bSuccess)
		    {
			    Bytes = Token.TokenData;
		    }
		    AsyncTask(ENamedThreads::GameThread,
		              [Weak, Bytes = MoveTemp(Bytes)]()
		              {
			              if (const TSharedPtr<FOperation> Self = Weak.Pin())
			              {
				              Self->ExchangeSteam(Bytes);
			              }
		              });
	    });
	Identity->GetLinkedAccountAuthToken(LocalUserIndex, TEXT("App"), Callback);
#else
	Fail(TEXT("LoginRequired"), TEXT("Provide a mod.io session. This build has no platform identity service."),
	     Website + TEXT("/me/access"));
#endif
}

void FOperation::ExchangeSteam(const TArray<uint8>& Ticket)
{
	// Some identity implementations can notify the same delegate again on subsequent ticket requests.
	if (!Complete || !Timer.IsValid() || !AccessToken.IsEmpty())
	{
		return;
	}
	FTSTicker::RemoveTicker(Timer);
	Timer.Reset();
	if (Ticket.IsEmpty())
	{
		Fail(TEXT("LoginRequired"), TEXT("Steam did not supply an encrypted app ticket."),
		     Website + TEXT("/me/access"));
		return;
	}
	const FHttpRequestRef Http = Api(TEXT("POST"), TEXT("/external/steamauth"));
	Http->SetContentAsString(TEXT("terms_agreed=false&appdata=") + FPlatformHttp::UrlEncode(FBase64::Encode(Ticket)));
	SendApi(Http,
	        [this](const FJsonObject& Reply)
	        {
		        AccessToken = String(Reply, TEXT("access_token"));
		        if (AccessToken.IsEmpty() || !ValidHeaderValue(AccessToken))
		        {
			        Fail(TEXT("LoginRequired"), TEXT("The Steam session could not sign in."),
			             Website + TEXT("/me/access"));
			        return;
		        }
		        Dispatch();
	        });
}

FHttpRequestRef FOperation::Api(const TCHAR* Verb, const FString& Path) const
{
	const FHttpRequestRef Http = FHttpModule::Get().CreateRequest();
	FString Url = BaseUrl + Path;
	if (AccessToken.IsEmpty())
	{
		Url += Url.Contains(TEXT("?")) ? TEXT("&api_key=") : TEXT("?api_key=");
		Url += FPlatformHttp::UrlEncode(ApiKey);
	}
	else
	{
		Http->SetHeader(TEXT("Authorization"), TEXT("Bearer ") + AccessToken);
	}
	Http->SetURL(Url);
	Http->SetVerb(Verb);
	Http->SetHeader(TEXT("Accept"), TEXT("application/json"));
	Http->SetHeader(TEXT("X-Modio-Platform"), Platform);
	if (!Portal.IsEmpty())
	{
		Http->SetHeader(TEXT("X-Modio-Portal"), Portal);
	}
	if (FCString::Strcmp(Verb, TEXT("GET")) != 0)
	{
		Http->SetHeader(TEXT("Content-Type"), TEXT("application/x-www-form-urlencoded"));
	}
	return Http;
}

void FOperation::Send(const FHttpRequestRef& Http, FOnResponse Next)
{
	Active = Http;
	Http->SetDelegateThreadPolicy(EHttpRequestDelegateThreadPolicy::CompleteOnGameThread);
	Http->OnProcessRequestComplete().BindLambda(
	    [Self = AsShared(), Next = MoveTemp(Next)](FHttpRequestPtr Sent, FHttpResponsePtr Reply, bool bConnected)
	    {
		    if (!Self->Complete || Self->Active.Pin() != Sent)
		    {
			    return;
		    }
		    Self->Active.Reset();
		    if (Reply && Reply->GetResponseCode() > 0 &&
		        (Reply->GetResponseCode() < 200 || Reply->GetResponseCode() >= 300))
		    {
			    Self->HttpFailure(*Reply);
		    }
		    else if (!bConnected || !Reply || Reply->GetResponseCode() <= 0)
		    {
			    if (Self->Sink && Self->Sink->IsError())
			    {
				    Self->Fail(TEXT("InvalidPackage"), TEXT("Unable to decode or write the mod.io package."));
				    return;
			    }
			    Self->Fail(TEXT("NetworkError"), TEXT("The mod.io transfer failed or timed out."));
		    }
		    else
		    {
			    Next(*Reply);
		    }
	    });
	// A failed start can also deliver the completion delegate synchronously.
	if (!Http->ProcessRequest() && Active.Pin().Get() == &Http.Get())
	{
		Fail(TEXT("NetworkError"), TEXT("Could not start the mod.io request."));
	}
}

void FOperation::SendApi(const FHttpRequestRef& Http, FOnJson Next)
{
	Send(Http,
	     [this, Next = MoveTemp(Next)](const IHttpResponse& Reply)
	     {
		     if (Reply.GetResponseCode() == 204)
		     {
			     Next(FJsonObject());
			     return;
		     }
		     const FObject Object = ParseObject(Reply.GetContentAsString());
		     if (!Object)
		     {
			     Fail(TEXT("InvalidResponse"), TEXT("Expected a JSON object from mod.io."));
			     return;
		     }
		     Next(*Object);
	     });
}

void FOperation::HttpFailure(const IHttpResponse& Response)
{
	const int32 Status = Response.GetResponseCode();
	const FObject Body = Sink ? nullptr : ParseObject(Response.GetContentAsString());
	const FObject Error = Body ? Child(*Body, TEXT("error")) : nullptr;
	const int64 Ref = Error ? Number(*Error, TEXT("error_ref")) : 0;
	FString Message = FString::Printf(TEXT("mod.io returned HTTP %d"), Status);
	if (Ref > 0)
	{
		Message += FString::Printf(TEXT(" (error_ref %lld)"), Ref);
	}
	Message += TEXT(".");
	if (Ref == 11074)
	{
		Fail(TEXT("UserActionRequired"), Message + TEXT(" Review the mod.io terms."), Website + TEXT("/terms"));
	}
	else if (Status == 401 || (Status == 403 && AccessToken.IsEmpty() && !Sink))
	{
		Fail(TEXT("LoginRequired"), Message + TEXT(" A valid mod.io session is required."),
		     Website + TEXT("/me/access"));
	}
	else if (Status == 403)
	{
		Fail(TEXT("Forbidden"), Message + TEXT(" Access was denied."));
	}
	else if (Status == 404 || Status == 410)
	{
		Fail(TEXT("NotFound"), Message + TEXT(" The requested resource is unavailable."));
	}
	else if (Status == 429)
	{
		const int32 Seconds = FCString::Atoi(*Response.GetHeader(TEXT("Retry-After")));
		if (Seconds > 0)
		{
			Message += FString::Printf(TEXT(" Retry in %d seconds."), Seconds);
		}
		Fail(TEXT("RateLimited"), MoveTemp(Message));
	}
	else if (Status == 400 || Status == 422)
	{
		Fail(TEXT("InvalidRequest"), MoveTemp(Message));
	}
	else
	{
		Fail(Status >= 500 ? TEXT("ServiceUnavailable") : TEXT("HttpError"), MoveTemp(Message));
	}
}

void FOperation::Track(const FHttpRequestRef& Http, int64 Offset, int64 Total, int64 Prefix)
{
	TransferTotal = Total;
	Http->OnRequestProgress64().BindLambda(
	    [Weak = TWeakPtr<FOperation>(AsShared()), Offset, Total, Prefix](FHttpRequestPtr Sent, uint64 Up, uint64 Down)
	    {
		    const TSharedPtr<FOperation> Self = Weak.Pin();
		    if (!Self || !Self->Complete || !Self->Progress || Self->Active.Pin() != Sent)
		    {
			    return;
		    }
		    const int64 Bytes = static_cast<int64>(Self->Sink ? Down : Up);
		    const int64 Position = FMath::Clamp(Offset + Bytes - Prefix, Offset, Total);
		    if (Position > Self->Reported)
		    {
			    Self->Reported = Position;
			    Self->Progress(Position, Total);
		    }
	    });
}

void FOperation::Cancel()
{
	if (Complete)
	{
		Fail(TEXT("Cancelled"), TEXT("The mod.io operation was cancelled."));
	}
}

void FOperation::Succeed()
{
	FModProviderResult Result;
	Result.bSuccess = true;
	if (!Item.ItemId.IsEmpty())
	{
		Result.Items.Add(MoveTemp(Item));
		Result.Total = 1;
	}
	if (Request.Operation == EModProviderOperation::Download)
	{
		Result.FilePath = Request.FilePath;
	}
	Finish(MoveTemp(Result));
}

void FOperation::Fail(FName Code, FString Message, FString ActionUrl)
{
	FModProviderResult Result;
	Result.ErrorCode = Code;
	Result.Error = MoveTemp(Message);
	Result.ActionUrl = MoveTemp(ActionUrl);
	if (!PublishedId.IsEmpty())
	{
		// A profile update is a separate server commit. Keep its locator available for retry.
		Result.Error += TEXT(" The profile was saved as mod.io item ") + PublishedId + TEXT(".");
		Result.Items.Add(Item);
		Result.Total = 1;
	}
	Finish(MoveTemp(Result));
}

void FOperation::Finish(FModProviderResult Result)
{
	if (!Complete)
	{
		return;
	}
	FComplete Notify = MoveTemp(Complete);
	if (Timer.IsValid())
	{
		FTSTicker::RemoveTicker(Timer);
		Timer.Reset();
	}
	if (const FHttpRequestPtr Http = Active.Pin())
	{
		Active.Reset();
		Http->CancelRequest();
	}
	if (Source)
	{
		Source->Cancel();
	}
	if (Sink)
	{
		Sink->Discard();
	}
	AccessToken.Reset();
	// Some HTTP backends finish a small file before the first progress tick. Completion is already irrevocable.
	if (Result.bSuccess && Progress && TransferTotal > 0 && Reported < TransferTotal)
	{
		Progress(TransferTotal, TransferTotal);
	}
	Notify(MoveTemp(Result));
}
} // namespace Mod::Distribution::Modio
