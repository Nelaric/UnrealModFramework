// Copyright (c) 2026 Nelaric Contributors
/** @file NexusOperation.cpp
 * @brief Enforces the Nexus API origin, runtime authentication, rate limits
 * and terminal callback contract.
 */
#include "NexusOperation.h"

#include "Dom/JsonValue.h"
#include "GenericPlatform/GenericPlatformHttp.h"
#include "HttpModule.h"
#include "Interfaces/IHttpResponse.h"
#include "Misc/App.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"
#include "NexusPackage.h"
#include "Serialization/JsonSerializer.h"

namespace Mod::Distribution::Nexus
{
namespace
{
constexpr TCHAR ApiOrigin[] = TEXT("https://api.nexusmods.com");
constexpr TCHAR Accounts[] = TEXT("https://www.nexusmods.com/settings/api-keys");

bool IsSlug(const FString& Value)
{
	if (Value.IsEmpty() || Value.Len() > 64)
	{
		return false;
	}
	for (TCHAR Ch : Value)
	{
		if (!((Ch >= 'a' && Ch <= 'z') || (Ch >= '0' && Ch <= '9') || Ch == '-' || Ch == '_'))
		{
			return false;
		}
	}
	return true;
}

bool IsHeaderValue(const FString& Value)
{
	for (TCHAR Ch : Value)
	{
		if (Ch < 32 || Ch > 126)
		{
			return false;
		}
	}
	return true;
}

bool IsBearerToken(const FString& Value)
{
	if (!Value.StartsWith(TEXT("eyJ"), ESearchCase::CaseSensitive))
	{
		return false;
	}
	int32 Separators = 0;
	for (TCHAR Ch : Value)
	{
		if (Ch == '.')
		{
			++Separators;
		}
	}
	return Separators == 2;
}

// Nexus consumes the daily budget first, then the hourly allowance. Prefer explicit server retry times.
FDateTime RetryTime(const IHttpResponse& Response)
{
	const FDateTime Now = FDateTime::UtcNow();
	const FString After = Response.GetHeader(TEXT("Retry-After"));
	int64 Seconds = 0;
	FDateTime Date;
	if (LexTryParseString(Seconds, *After) && Seconds > 0 && Seconds <= 86400)
	{
		return Now + FTimespan::FromSeconds(Seconds);
	}
	if ((!After.IsEmpty() && FDateTime::ParseHttpDate(After, Date) && Date > Now) ||
	    (FDateTime::ParseIso8601(*Response.GetHeader(TEXT("X-RL-Hourly-Reset")), Date) && Date > Now))
	{
		return Date;
	}
	return Now + FTimespan::FromMinutes(1);
}
} // namespace

TSharedPtr<FJsonObject> Object(const FJsonObject& Parent, const TCHAR* Key)
{
	const TSharedPtr<FJsonObject>* Child = nullptr;
	return Parent.TryGetObjectField(Key, Child) ? *Child : nullptr;
}

FString Field(const FJsonObject& Parent, const TCHAR* Key)
{
	FString Value;
	Parent.TryGetStringField(Key, Value);
	return Value;
}

bool IsId(const FString& Value)
{
	if (Value.IsEmpty() || Value.Len() > 20 || Value[0] == '0')
	{
		return false;
	}
	for (TCHAR Ch : Value)
	{
		if (Ch < '0' || Ch > '9')
		{
			return false;
		}
	}
	return true;
}

bool IsStorageUrl(const FString& Url)
{
	if (!Url.StartsWith(TEXT("https://")) || !IsHeaderValue(Url) || Url.Contains(TEXT("\\")) || Url.Contains(TEXT(" ")))
	{
		return false;
	}
	const FString Host = FGenericPlatformHttp::GetUrlDomainAndPort(Url);
	return !Host.IsEmpty() && !Host.Contains(TEXT("@")) && !Host.Contains(TEXT(":")) && Host.Contains(TEXT("."));
}

FOperation::FOperation(FRuntime& InRuntime, const FProviderContext& InContext, const FModProviderRequest& InRequest,
                       FProgress InProgress, FComplete InComplete)
    : Runtime(InRuntime), Context(InContext), Request(InRequest), Progress(MoveTemp(InProgress)),
      Complete(MoveTemp(InComplete)), Item(InRequest.Listing)
{
	Item.Provider = Context.Provider;
	// Never echo caller-supplied NXM keys in results.
	Item.DownloadUrl.Reset();
	QuotaKey =
	    FString::Printf(TEXT("%s/%d/%s"), *Context.Provider.ToString(), Context.LocalUserIndex, *Context.AccountId);
}

void FOperation::Start()
{
	FString Base;
	GConfig->GetString(*Context.Section, TEXT("BaseUrl"), Base, GGameIni);
	Base.RemoveFromEnd(TEXT("/"));
	GConfig->GetString(*Context.Section, TEXT("GameDomain"), Domain, GGameIni);
	Domain.ToLowerInline();
	if (!IsSlug(Domain) || (!Base.IsEmpty() && !Base.Equals(ApiOrigin, ESearchCase::IgnoreCase)))
	{
		Fail(TEXT("InvalidConfiguration"),
		     TEXT("Set GameDomain to the Nexus game slug and use the official API origin."));
		return;
	}
	if (!IsHeaderValue(Context.AccessToken))
	{
		LoginRequired();
		return;
	}
	const EModProviderOperation Operation = Request.Operation;
	if (Operation == EModProviderOperation::CheckConnection)
	{
		if (Context.AccessToken.IsEmpty())
		{
			ResolveGame();
		}
		else
		{
			// This endpoint requires a valid app key or bearer token and does not return the key.
			Api(TEXT("/v3/content-settings"), &FOperation::OnAccount);
		}
		return;
	}
	if (Operation == EModProviderOperation::Search)
	{
		Search();
		return;
	}
	if (!Item.ItemId.IsEmpty() && !IsId(Item.ItemId))
	{
		Fail(TEXT("InvalidRequest"), TEXT("Nexus ItemId must be a game-scoped numeric mod ID."));
		return;
	}
	if (Operation == EModProviderOperation::Publish && Item.ItemId.IsEmpty() && !Item.Guid.IsValid())
	{
		Fail(TEXT("UserActionRequired"), TEXT("Create a Nexus mod page first and provide its ID."), Website());
		return;
	}
	if (Operation == EModProviderOperation::Download || Operation == EModProviderOperation::Publish)
	{
		if (Context.AccessToken.IsEmpty())
		{
			LoginRequired();
			return;
		}
		if (Request.FilePath.IsEmpty() || FPaths::IsRelative(Request.FilePath))
		{
			Fail(TEXT("InvalidRequest"), TEXT("A complete local transfer path is required."));
			return;
		}
	}
	if (Item.ItemId.IsEmpty())
	{
		if (!Item.Guid.IsValid())
		{
			Fail(TEXT("InvalidRequest"), TEXT("Provide a Nexus mod ID or a declared UMF GUID."));
			return;
		}
		Search();
		return;
	}
	ResolveItem();
}

void FOperation::Api(const FString& Path, FApiStep Next, const TSharedPtr<FJsonObject>& Body, const TCHAR* Verb)
{
	if (const FDateTime* Retry = Runtime.RetryAt.Find(QuotaKey))
	{
		if (*Retry > FDateTime::UtcNow())
		{
			Fail(TEXT("RateLimited"), TEXT("Nexus API quota exhausted. Retry after ") + Retry->ToIso8601());
			return;
		}
		Runtime.RetryAt.Remove(QuotaKey);
	}

	const FHttpRequestRef Http = FHttpModule::Get().CreateRequest();
	Http->SetURL(FString(ApiOrigin) + Path);
	Http->SetVerb(Verb ? Verb : (Body ? TEXT("POST") : TEXT("GET")));
	Http->SetHeader(TEXT("Accept"), TEXT("application/json"));
	FString Version;
	GConfig->GetString(TEXT("/Script/EngineSettings.GeneralProjectSettings"), TEXT("ProjectVersion"), Version,
	                   GGameIni);
	Http->SetHeader(TEXT("Application-Name"), FApp::GetProjectName());
	Http->SetHeader(TEXT("Application-Version"),
	                Version.IsEmpty() || !IsHeaderValue(Version) ? TEXT("1.0.0") : Version);

	// The runtime owns login mode and session renewal. A non-JWT value is a Nexus application API key.
	if (!Context.AccessToken.IsEmpty())
	{
		if (Context.AccessToken.StartsWith(TEXT("Bearer ")))
		{
			Http->SetHeader(TEXT("Authorization"), Context.AccessToken);
		}
		else if (IsBearerToken(Context.AccessToken))
		{
			Http->SetHeader(TEXT("Authorization"), TEXT("Bearer ") + Context.AccessToken);
		}
		else
		{
			Http->SetHeader(TEXT("apikey"), Context.AccessToken);
		}
	}
	if (Body)
	{
		FString Json;
		if (!FJsonSerializer::Serialize(Body.ToSharedRef(), TJsonWriterFactory<>::Create(&Json)))
		{
			Fail(TEXT("InvalidRequest"), TEXT("Could not encode the Nexus request."));
			return;
		}
		Http->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
		Http->SetContentAsString(Json);
	}
	ApiStep = Next;
	Send(Http);
}

void FOperation::Send(const FHttpRequestRef& Http, FStorageStep StorageStep)
{
	Pending = Http;
	Http->SetDelegateThreadPolicy(EHttpRequestDelegateThreadPolicy::CompleteOnGameThread);
	Http->SetActivityTimeout(60.0f);
	if (StorageStep == &FOperation::OnDownloaded || StorageStep == &FOperation::OnPart)
	{
		Http->OnRequestProgress64().BindSP(AsShared(), &FOperation::OnProgress);
	}
	Http->OnProcessRequestComplete().BindSP(AsShared(), &FOperation::OnResponse, StorageStep);
	// Some backends deliver the failure callback from inside ProcessRequest.
	if (!Http->ProcessRequest() && Pending == Http)
	{
		Fail(TEXT("NetworkError"), TEXT("The Nexus HTTP request could not start."));
	}
}

void FOperation::OnProgress(FHttpRequestPtr Http, uint64 Sent, uint64 Received)
{
	if (Progress && Pending == Http)
	{
		const int64 Done = Source ? PartIndex * PartSize + static_cast<int64>(Sent) : static_cast<int64>(Received);
		const int64 Total = Source ? Source->Size() : Item.Size;
		Progress(Done, Total);
	}
}

bool FOperation::AcceptStatus(const IHttpResponse& Response, bool bStorage)
{
	const int32 Status = Response.GetResponseCode();
	const bool bExhausted = Response.GetHeader(TEXT("X-RL-Daily-Remaining")) == TEXT("0") &&
	                        Response.GetHeader(TEXT("X-RL-Hourly-Remaining")) == TEXT("0");
	if (!bStorage && (Status == 429 || bExhausted))
	{
		Runtime.RetryAt.Add(QuotaKey, RetryTime(Response));
	}
	if (Status >= 200 && Status < 300)
	{
		return true;
	}
	if (Status == 429)
	{
		const FDateTime Retry = bStorage ? RetryTime(Response) : Runtime.RetryAt.FindChecked(QuotaKey);
		Fail(TEXT("RateLimited"), TEXT("Nexus rate limit reached. Retry after ") + Retry.ToIso8601());
	}
	else if (!bStorage && (Status == 401 || (Status == 403 && Context.AccessToken.IsEmpty())))
	{
		LoginRequired();
	}
	else if (Request.Operation == EModProviderOperation::Download &&
	         (Status == 403 || Status == 410 || (Status == 400 && ApiStep == &FOperation::OnLinks)))
	{
		Fail(TEXT("UserActionRequired"), TEXT("Check file availability and authorize this download on Nexus Mods."),
		     Item.DownloadUrl.IsEmpty() ? Website() : Item.DownloadUrl);
	}
	else if (Status == 403 || Status == 451)
	{
		Fail(TEXT("UserActionRequired"), TEXT("Check account, application and content permissions on Nexus Mods."),
		     Website());
	}
	else if (Status == 404)
	{
		Fail(TEXT("NotFound"), TEXT("The requested Nexus resource is unavailable."), Website());
	}
	else
	{
		// API error bodies can include account data or signed query strings.
		Fail(TEXT("HttpError"), FString::Printf(TEXT("Nexus request failed (HTTP %d)."), Status), Website());
	}
	return false;
}

void FOperation::OnResponse(FHttpRequestPtr Http, FHttpResponsePtr Response, bool bConnected, FStorageStep StorageStep)
{
	if (Pending != Http || !Complete)
	{
		return;
	}
	Pending.Reset();
	// A streamed error page can also abort the package writer. Preserve its HTTP status for user actions.
	if (Response && Response->GetResponseCode() > 0 && !AcceptStatus(*Response, StorageStep != nullptr))
	{
		return;
	}
	if (!bConnected || !Response || Response->GetResponseCode() <= 0)
	{
		Fail(TEXT("TransferFailed"), TEXT("The Nexus transfer was interrupted or the package stream was invalid."));
		return;
	}
	if (StorageStep)
	{
		(this->*StorageStep)(*Response);
		return;
	}

	if (Response->GetResponseCode() == 204 && ApiStep == &FOperation::OnPageReady)
	{
		OnPageReady(FJsonObject());
		return;
	}
	TSharedPtr<FJsonObject> Root;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Response->GetContentAsString()), Root) || !Root)
	{
		Fail(TEXT("InvalidResponse"), TEXT("Expected a JSON object from Nexus Mods."));
		return;
	}
	const TArray<TSharedPtr<FJsonValue>>* Errors = nullptr;
	if (Root->TryGetArrayField(TEXT("errors"), Errors) && !Errors->IsEmpty())
	{
		const TSharedPtr<FJsonObject>* Error = nullptr;
		if ((*Errors)[0]->TryGetObject(Error))
		{
			const TSharedPtr<FJsonObject> Extensions = Object(**Error, TEXT("extensions"));
			const FString Code = Extensions ? Field(*Extensions, TEXT("code")) : FString();
			if (Code == TEXT("UNAUTHENTICATED") || (Code == TEXT("FORBIDDEN") && Context.AccessToken.IsEmpty()))
			{
				LoginRequired();
				return;
			}
			if (Code == TEXT("RATE_LIMITED"))
			{
				Runtime.RetryAt.Add(QuotaKey, RetryTime(*Response));
				Fail(TEXT("RateLimited"), TEXT("Nexus has temporarily limited catalog requests."));
				return;
			}
			if (Code == TEXT("FORBIDDEN"))
			{
				Fail(TEXT("UserActionRequired"), TEXT("Check access to this content on Nexus Mods."), Website());
				return;
			}
		}
		Fail(TEXT("CatalogError"), TEXT("Nexus Mods rejected the catalog query."), Website());
		return;
	}
	const TSharedPtr<FJsonObject> Data = Object(*Root, TEXT("data"));
	if (!Data)
	{
		Fail(TEXT("InvalidResponse"), TEXT("The Nexus response has no data object."));
		return;
	}
	(this->*ApiStep)(*Data);
}

void FOperation::Finish(FModProviderResult Result)
{
	// Remove the request before cancellation. Some backends invoke their delegate synchronously.
	FComplete Done = MoveTemp(Complete);
	FTSTicker::RemoveTicker(Poll);
	if (Pending)
	{
		FHttpRequestPtr Http = MoveTemp(Pending);
		Http->OnProcessRequestComplete().Unbind();
		Http->OnRequestProgress64().Unbind();
		Http->CancelRequest();
	}
	if (Sink)
	{
		Sink->Discard();
	}
	if (PartRead.IsValid())
	{
		// Cancellation must release the caller's source file before handing control back.
		PartRead.Wait();
	}
	Source.Reset();
	Runtime.Active.RemoveSingleSwap(AsShared());
	Done(MoveTemp(Result));
}

void FOperation::Cancel()
{
	if (Complete)
	{
		Fail(TEXT("Cancelled"), TEXT("Nexus request cancelled."));
	}
}

void FOperation::Fail(FName Code, const FString& Message, const FString& Action)
{
	FModProviderResult Result{};
	Result.ErrorCode = Code;
	Result.Error = Message;
	Result.ActionUrl = Action;
	if (bPublished)
	{
		Result.ErrorCode = TEXT("UserActionRequired");
		Result.Error = TEXT("Nexus accepted the file version. Finish its metadata on the website. ") + Message;
		Result.ActionUrl = Website();
		Result.Items.Add(Item);
		Result.Total = 1;
	}
	Finish(MoveTemp(Result));
}

void FOperation::LoginRequired()
{
	Fail(TEXT("LoginRequired"), TEXT("Authorize this application on Nexus Mods and update the runtime session."),
	     Accounts);
}

FString FOperation::Website(const FString& FileId) const
{
	if (Item.ItemId.IsEmpty() && Request.Operation == EModProviderOperation::Publish)
	{
		return TEXT("https://www.nexusmods.com/mods/add");
	}
	FString Url = TEXT("https://www.nexusmods.com/") + Domain;
	if (IsId(Item.ItemId))
	{
		Url += TEXT("/mods/") + Item.ItemId + TEXT("?tab=files");
		if (!FileId.IsEmpty())
		{
			Url += TEXT("&file_id=") + FileId;
		}
	}
	return Url;
}

void FOperation::Succeed()
{
	FModProviderResult Result{};
	Result.bSuccess = true;
	if (Request.Operation != EModProviderOperation::CheckConnection)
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
} // namespace Mod::Distribution::Nexus
