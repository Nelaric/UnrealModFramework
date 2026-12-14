// Copyright (c) 2026 Nelaric Contributors
/** @file ModHttpProvider.cpp
 * @brief Dispatches the built-in HTTP providers and owns request,
 * cancellation and retry lifetimes.
 */
#include "ModHttpProvider.h"

#include "ModHttpCatalog.h"
#include "ModHttpTransfer.h"

#include "Async/Async.h"
#include "Containers/Ticker.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "HttpModule.h"
#include "Misc/Char.h"
#include "Misc/ConfigCacheIni.h"
#include "ModGameConfig.h"
#include "Misc/Paths.h"

namespace Mod::Distribution::Http
{
namespace
{
constexpr int32 MaxRetries = 3;
constexpr int32 MaxRetryDelay = 60;

FString Setting(const FString& Section, const TCHAR* Key)
{
	FString Value;
	GConfig->GetString(*Section, Key, Value, Mod::GameModIni());
	return Value.TrimStartAndEnd();
}

bool IsBearerToken(const FString& Token)
{
	// RFC 6750 b64token. Control characters and whitespace must never reach a request header.
	bool bPadding = false;
	for (const TCHAR C : Token)
	{
		if (C == TEXT('='))
		{
			bPadding = true;
			continue;
		}
		if (bPadding || C >= 127 ||
		    (!FChar::IsAlnum(C) && C != TEXT('-') && C != TEXT('.') && C != TEXT('_') && C != TEXT('~') &&
		     C != TEXT('+') && C != TEXT('/')))
		{
			return false;
		}
	}
	return !Token.IsEmpty() && Token[0] != TEXT('=');
}

bool IsTransient(int32 Status)
{
	return Status == 408 || Status == 425 || Status == 429 || Status == 500 || Status == 502 || Status == 503 ||
	       Status == 504;
}

/** @brief A download selected by GUID first resolves its release in the
 * catalog. Each stage gets its own retry budget.
 */
enum class EStage : uint8
{
	Catalog,
	Download,
	Publish,
	Probe
};

/** @brief Game-thread state for one Execute call. Only the response stream
 * and JSON task run elsewhere.
 * @invariant At most one live HTTP attempt or catalog query. Completion
 * retires the callback before invoking it.
 */
class FOperation
{
public:
	FOperation(const FProviderContext& Context, const FModProviderRequest& Request, FProgress InProgress,
	           FComplete InComplete)
	    : Input(Request), Progress(MoveTemp(InProgress)), Complete(MoveTemp(InComplete))
	{
		Catalog.Provider = Context.Provider;
		Catalog.GameId = Setting(Context.Section, TEXT("GameId"));
		const FString BaseUrl = Setting(Context.Section, TEXT("BaseUrl"));
		Catalog.Base = FEndpoint::Parse(BaseUrl);
		bInvalidBase = !BaseUrl.IsEmpty() && (Catalog.Base.Url.IsEmpty() || BaseUrl.Contains(TEXT("?")));
		UploadUrl = Setting(Context.Section, TEXT("UploadUrl"));

		const FString Login = Setting(Context.Section, TEXT("LoginMode"));
		bAllowAmbient = Login.IsEmpty() || Login.Equals(TEXT("Auto"), ESearchCase::IgnoreCase);
		if (!Login.Equals(TEXT("Anonymous"), ESearchCase::IgnoreCase))
		{
			AccessToken = Context.AccessToken;
		}
	}

	void Start(bool bCatalogProvider)
	{
		if (bInvalidBase)
		{
			Fail(TEXT("InvalidConfiguration"), TEXT("BaseUrl must be an HTTP(S) directory URL."));
			return;
		}
		const bool bFile =
		    Input.Operation == EModProviderOperation::Download || Input.Operation == EModProviderOperation::Publish;
		if (bFile && (Input.FilePath.IsEmpty() || FPaths::IsRelative(Input.FilePath) ||
		              FPaths::GetCleanFilename(Input.FilePath).IsEmpty()))
		{
			Fail(TEXT("InvalidPath"), TEXT("The operation requires an absolute local file path."));
			return;
		}
		if (Input.Operation == EModProviderOperation::Publish)
		{
			PrepareUpload();
			return;
		}
		if (!bCatalogProvider && Input.Operation == EModProviderOperation::Download &&
		    !Input.Listing.DownloadUrl.IsEmpty())
		{
			PrepareDownload(Input.Listing);
			return;
		}
		if (!bCatalogProvider && Input.Operation == EModProviderOperation::CheckConnection)
		{
			Stage = EStage::Probe;
			Target =
			    Input.Listing.DownloadUrl.IsEmpty() ? Catalog.Base : Catalog.Base.Resolve(Input.Listing.DownloadUrl);
			return;
		}

		Stage = EStage::Catalog;
		Target = Catalog.Base.Resolve(TEXT("Catalog.json"));
	}

	void Tick()
	{
		if (bFinished)
		{
			return;
		}
		if (Query.IsValid())
		{
			if (Query.IsReady())
			{
				OnCatalog(Query.Consume());
			}
			return;
		}
		if (!Transfer)
		{
			if (FPlatformTime::Seconds() >= RetryAt)
			{
				StartAttempt();
			}
			return;
		}

		FReply Reply;
		if (!Transfer->TakeReply(Reply))
		{
			ReportProgress(*Transfer);
			return;
		}

		// Detach first. Both progress and completion callbacks may synchronously cancel or start operations.
		const TSharedPtr<FTransfer> FinishedTransfer = MoveTemp(Transfer);
		Active.Reset();
		if (AcceptReply(Reply))
		{
			OnSuccess(*FinishedTransfer, MoveTemp(Reply.Body));
		}
	}

	void Cancel()
	{
		if (bFinished)
		{
			return;
		}
		if (Transfer)
		{
			StopAttempt();
		}
		Fail(TEXT("Cancelled"), TEXT("The HTTP operation was cancelled."));
	}

	bool CanRelease() const
	{
		return bFinished && (!Query.IsValid() || Query.IsReady());
	}

	// Only module shutdown waits for worker code. Ordinary cancellation completes immediately.
	void Shutdown()
	{
		Cancel();
		if (Query.IsValid())
		{
			Query.Wait();
		}
	}

private:
	void Finish(FModProviderResult Result)
	{
		if (bFinished)
		{
			return;
		}
		bFinished = true;
		AccessToken.Empty();
		FComplete Deliver = MoveTemp(Complete);
		Deliver(MoveTemp(Result));
	}

	void Fail(FName Code, FString Message)
	{
		Finish(MakeFailure(Code, MoveTemp(Message)));
	}

	void RequireLogin(bool bUserAction)
	{
		FModProviderResult Result =
		    bUserAction ? MakeFailure(TEXT("UserActionRequired"), TEXT("The service denied access to this resource."))
		                : MakeFailure(TEXT("LoginRequired"), TEXT("The service requires authentication."));
		// Never expose a signed request URL, a Location header or an arbitrary error body as a login link.
		Result.ActionUrl = Target.Origin;
		Finish(MoveTemp(Result));
	}

	void PrepareUpload()
	{
		if (UploadUrl.IsEmpty())
		{
			Fail(TEXT("Unsupported"), TEXT("Publishing requires a configured UploadUrl."));
			return;
		}
		Stage = EStage::Publish;
		Target = Catalog.Base.Resolve(UploadUrl);
		Input.Listing.Size = IFileManager::Get().FileSize(*Input.FilePath);
		if (Input.Listing.Size <= 0)
		{
			Fail(TEXT("InvalidFile"), TEXT("The upload source is missing or empty."));
			return;
		}
		UploadHeader = EncodePublication(Catalog, Input, Input.Listing.Size);
		if (UploadHeader.IsEmpty())
		{
			Fail(TEXT("InvalidListing"), TEXT("Publishing requires a mod GUID and valid dependency GUIDs."));
		}
	}

	void PrepareDownload(FModListing Listing)
	{
		Stage = EStage::Download;
		Target = Catalog.Base.Resolve(Listing.DownloadUrl);
		if (Target.Url.IsEmpty() || Listing.Size < 0)
		{
			Fail(TEXT("InvalidListing"), TEXT("The release needs a valid download URL and a non-negative size."));
			return;
		}

		Listing.Provider = Catalog.Provider;
		Listing.DownloadUrl = Target.Url;
		if (Listing.ItemId.IsEmpty())
		{
			if (Listing.Guid.IsValid())
			{
				Listing.ItemId = Listing.Guid.ToString(EGuidFormats::DigitsWithHyphensLower);
			}
			else
			{
				// A URL-only request may have no declared identity until archive inspection.
				int32 QueryStart;
				Listing.ItemId = Target.Url.FindChar(TEXT('?'), QueryStart) ? Target.Url.Left(QueryStart) : Target.Url;
			}
		}
		Download.Path = Input.FilePath;
		Download.Size = Listing.Size;
		Input.Listing = MoveTemp(Listing);
		Retries = 0;
		RetryAt = 0;
	}

	void OnCatalog(FModProviderResult Result)
	{
		if (Result.bSuccess && Input.Operation == EModProviderOperation::Download)
		{
			PrepareDownload(MoveTemp(Result.Items[0]));
			return;
		}
		Finish(MoveTemp(Result));
	}

	bool ApplyAuthorization(IHttpRequest& Request)
	{
		// Trust comes from instance configuration, never from an item, redirect, or response. A dedicated
		// upload-only instance can use its configured UploadUrl as the trust anchor for that PUT alone.
		const bool bUploadOnly = Stage == EStage::Publish && Catalog.Base.Url.IsEmpty();
		const bool bTrusted = Target.CanAuthenticateWith(bUploadOnly ? Target : Catalog.Base);
		const bool bUseAmbient = bTrusted && bAllowAmbient && AccessToken.IsEmpty();
		for (const TPair<FString, FString>& Header : FHttpModule::Get().GetDefaultHeaders())
		{
			// UE copies module-wide headers into new requests. Never send ambient credentials to a public
			// mirror, or combine them with a different player's token. Keep ordinary negotiation headers.
			const FString Key = Header.Key.ToLower();
			const bool bPublic = Key == TEXT("user-agent") || Key == TEXT("accept") || Key == TEXT("accept-language");
			const bool bSession = Key == TEXT("authorization") || Key == TEXT("cookie");
			if (!bPublic && !(bSession && bUseAmbient))
			{
				Request.SetHeader(Header.Key, TEXT(""));
			}
		}
		if (bTrusted && !AccessToken.IsEmpty())
		{
			if (!IsBearerToken(AccessToken))
			{
				RequireLogin(false);
				return false;
			}
			// UE backends follow redirects internally. Use only standard Authorization, which receives
			// platform redirect protection. The stream independently checks the final scheme, host and port.
			Request.SetHeader(TEXT("Authorization"), TEXT("Bearer ") + AccessToken);
		}
		return true;
	}

	void StopAttempt()
	{
		// Close the writer before cancellation can release the caller's staging path. HTTP delegates
		// do not own the operation and can otherwise survive it until the backend processes the abort.
		Transfer->Stop();
		Active->OnStatusCodeReceived().Unbind();
		Active->OnHeaderReceived().Unbind();
		Active->OnRequestProgress64().Unbind();
		Active->OnProcessRequestComplete().Unbind();
		Active->CancelRequest();
		Active.Reset();
		Transfer.Reset();
	}

	void StartAttempt()
	{
		if (Target.Url.IsEmpty())
		{
			Fail(TEXT("InvalidUrl"), TEXT("The HTTP provider requires a valid endpoint for this operation."));
			return;
		}

		const FHttpRequestRef Request = FHttpModule::Get().CreateRequest();
		Request->SetURL(Target.Url);
		const TCHAR* ReadVerb = Stage == EStage::Probe ? TEXT("HEAD") : TEXT("GET");
		Request->SetVerb(Stage == EStage::Publish ? TEXT("PUT") : ReadVerb);
		if (!ApplyAuthorization(*Request))
		{
			return;
		}
		Request->SetActivityTimeout(60.0f);
		if (Stage == EStage::Download || Stage == EStage::Publish)
		{
			// A whole-request deadline would interrupt large files even while bytes continue to arrive.
			Request->SetTimeout(0.0f);
		}
		if (Stage == EStage::Catalog || Stage == EStage::Publish)
		{
			Request->SetHeader(TEXT("Accept"), TEXT("application/json"));
		}
		if (Stage == EStage::Publish)
		{
			Request->SetHeader(TEXT("Content-Type"), TEXT("application/octet-stream"));
			Request->SetHeader(TEXT("X-Mod-Listing"), UploadHeader);
			if (!Request->SetContentAsStreamedFile(Input.FilePath))
			{
				Fail(TEXT("FileRead"), TEXT("The HTTP backend could not stream the upload source."));
				return;
			}
		}

		Transfer = MakeShared<FTransfer>();
		if (!Transfer->Attach(Request, Target, Download))
		{
			Transfer.Reset();
			Fail(TEXT("StreamingUnavailable"), TEXT("This HTTP backend cannot stream response bodies."));
			return;
		}
		Active = Request;
		if (!Request->ProcessRequest())
		{
			// Some backends also deliver a deferred failure callback after returning false.
			StopAttempt();
			if (!ScheduleRetry(0))
			{
				Fail(TEXT("ConnectionFailed"), TEXT("The HTTP request could not be started."));
			}
		}
	}

	bool ScheduleRetry(int32 RetryAfter)
	{
		if (Retries >= MaxRetries || RetryAfter > MaxRetryDelay)
		{
			return false;
		}
		const int32 Delay = FMath::Max(1 << Retries, RetryAfter);
		RetryAt = FPlatformTime::Seconds() + Delay;
		++Retries;
		return true;
	}

	bool AcceptReply(const FReply& Reply)
	{
		switch (Reply.Error)
		{
		case EReceiveError::Redirect:
			Fail(TEXT("UnsafeRedirect"), TEXT("The HTTP response came from a different origin."));
			return false;
		case EReceiveError::FileWrite:
			Fail(TEXT("FileWrite"), TEXT("The download destination could not be opened, written or flushed."));
			return false;
		case EReceiveError::TooLarge:
			Fail(TEXT("ResponseTooLarge"), TEXT("The HTTP metadata response exceeds 16 MiB."));
			return false;
		case EReceiveError::InvalidPayload:
			Fail(TEXT("InvalidPayload"), TEXT("The package encoding or size is invalid."));
			return false;
		case EReceiveError::InvalidRange:
		case EReceiveError::None:
			break;
		}

		if (Stage == EStage::Download && (Reply.Status == 416 || Reply.Error == EReceiveError::InvalidRange))
		{
			if (!Download.bRestart && ScheduleRetry(Reply.RetryAfter))
			{
				Download.bRestart = true;
				Download.Validator.Reset();
				return false;
			}
			Fail(TEXT("InvalidRange"), TEXT("The service did not return a usable download range."));
			return false;
		}
		if (Reply.Status == 401 || Reply.Status == 403)
		{
			RequireLogin(Reply.Status == 403);
			return false;
		}

		const bool bSuccessStatus = Reply.Status >= 200 && Reply.Status < 300;
		if (!Reply.bConnected || !bSuccessStatus)
		{
			const bool bInterrupted = !Reply.bConnected && (Reply.Status <= 0 || bSuccessStatus);
			if ((bInterrupted || IsTransient(Reply.Status)) && ScheduleRetry(Reply.RetryAfter))
			{
				if (Stage == EStage::Download && bSuccessStatus)
				{
					Download.bRestart = false;
					Download.Validator = Reply.Validator;
				}
				return false;
			}
			if (bInterrupted)
			{
				Fail(TEXT("ConnectionFailed"), TEXT("The HTTP transfer did not complete."));
			}
			else
			{
				const FName Code = Reply.Status == 404 ? FName(TEXT("NotFound")) : FName(TEXT("HttpError"));
				Fail(Code, FString::Printf(TEXT("The service returned HTTP %d."), Reply.Status));
			}
			return false;
		}

		if ((Stage == EStage::Download && Reply.Status != 200 && Reply.Status != 206) ||
		    (Stage == EStage::Catalog && Reply.Status != 200))
		{
			Fail(TEXT("InvalidResponse"), TEXT("The service did not return the requested representation."));
			return false;
		}
		return true;
	}

	void ReportProgress(const FTransfer& Attempt, bool bFinal = false)
	{
		if (!Progress || Stage == EStage::Probe ||
		    (Stage == EStage::Catalog && Input.Operation == EModProviderOperation::Download))
		{
			return;
		}
		const bool bUpload = Stage == EStage::Publish;
		const int64 Bytes = bUpload ? (bFinal ? Input.Listing.Size : Attempt.Sent.load()) : Attempt.Received.load();
		int64 Total = bUpload ? Input.Listing.Size : Attempt.Total.load();
		if (bFinal && Total <= 0)
		{
			Total = Bytes;
		}
		if (Bytes != LastBytes || Total != LastTotal)
		{
			LastBytes = Bytes;
			LastTotal = Total;
			Progress(Bytes, Total);
		}
	}

	void OnSuccess(const FTransfer& Attempt, TArray<uint8> Body)
	{
		ReportProgress(Attempt, true);
		if (bFinished)
		{
			return;
		}
		if (Stage == EStage::Catalog)
		{
			// Worker inputs are value snapshots. It cannot access a player, token, file handle or callback.
			Query = Async(EAsyncExecution::ThreadPool, [Context = Catalog, Request = Input, Data = MoveTemp(Body)]()
			              { return QueryCatalog(Context, Request, Data); });
			return;
		}
		if (Stage == EStage::Publish)
		{
			Finish(ReadPublication(Catalog, MoveTemp(Input.Listing), Body));
			return;
		}

		FModProviderResult Result;
		Result.bSuccess = true;
		if (Stage == EStage::Download)
		{
			Input.Listing.Size = Attempt.Received.load();
			Result.Items.Add(MoveTemp(Input.Listing));
			Result.Total = 1;
			Result.FilePath = Input.FilePath;
		}
		Finish(MoveTemp(Result));
	}

	FCatalogContext Catalog;
	FModProviderRequest Input;
	FProgress Progress;
	FComplete Complete;
	FString AccessToken;
	FString UploadUrl;
	FString UploadHeader;
	bool bInvalidBase = false;
	bool bAllowAmbient = false;
	bool bFinished = false;

	EStage Stage = EStage::Catalog;
	FEndpoint Target;
	FDownloadTarget Download;
	FHttpRequestPtr Active;
	TSharedPtr<FTransfer> Transfer;
	TFuture<FModProviderResult> Query;
	int32 Retries = 0;
	double RetryAt = 0;
	int64 LastBytes = -1;
	int64 LastTotal = -1;
};

// The ticker owns live operations even if the caller discards its cancellation function. Canceled
// queries are retained only until their worker has exited, so module shutdown can join them safely.
TArray<TSharedRef<FOperation>> Operations;
FTSTicker::FDelegateHandle Ticker;
bool bCatalogRegistered = false;
bool bDirectRegistered = false;

bool TickOperations(float)
{
	// Delivery can enqueue more operations. Start those on the next tick without invalidating this traversal.
	const TArray<TSharedRef<FOperation>> Snapshot = Operations;
	for (const TSharedRef<FOperation>& Operation : Snapshot)
	{
		Operation->Tick();
	}
	Operations.RemoveAllSwap([](const TSharedRef<FOperation>& Operation) { return Operation->CanRelease(); });
	if (Operations.IsEmpty())
	{
		Ticker.Reset();
		return false;
	}
	return true;
}

/** @brief Stateless per-instance adapter. Catalog providers resolve releases
 * from the configured directory. Direct providers can additionally download
 * a caller-supplied URL without contacting a catalog.
 */
class FProvider final : public IProvider
{
public:
	FProvider(FName Instance, bool bInCatalogProvider)
	    : Section(TEXT("ModDistribution.Provider.") + Instance.ToString()), bCatalogProvider(bInCatalogProvider)
	{
	}

	bool Supports(EModProviderOperation Operation) const override
	{
		switch (Operation)
		{
		case EModProviderOperation::Search:
		case EModProviderOperation::Details:
		case EModProviderOperation::Versions:
		case EModProviderOperation::Statistics:
			return bCatalogProvider || !Setting(Section, TEXT("BaseUrl")).IsEmpty();
		case EModProviderOperation::Download:
		case EModProviderOperation::CheckConnection:
			return true;
		case EModProviderOperation::Publish:
			return !Setting(Section, TEXT("UploadUrl")).IsEmpty();
		default:
			return false;
		}
	}

	TFunction<void()> Execute(const FProviderContext& Context, const FModProviderRequest& Request, FProgress Progress,
	                          FComplete Complete) override
	{
		const TSharedRef<FOperation> Operation =
		    MakeShared<FOperation>(Context, Request, MoveTemp(Progress), MoveTemp(Complete));
		Operation->Start(bCatalogProvider);
		if (Operation->CanRelease())
		{
			return {};
		}
		Operations.Add(Operation);
		if (!Ticker.IsValid())
		{
			Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&TickOperations));
		}

		const TWeakPtr<FOperation> Weak = Operation;
		return [Weak]()
		{
			if (const TSharedPtr<FOperation> Pending = Weak.Pin())
			{
				Pending->Cancel();
			}
		};
	}

private:
	FString Section;
	bool bCatalogProvider;
};
} // namespace
} // namespace Mod::Distribution::Http

namespace Mod::Distribution
{
void RegisterHttpProviders()
{
	if (!Http::bCatalogRegistered)
	{
		Http::bCatalogRegistered = RegisterProviderFactory(TEXT("HttpCatalog"), [](FName Instance)
		                                                   { return MakeShared<Http::FProvider>(Instance, true); });
	}
	if (!Http::bDirectRegistered)
	{
		Http::bDirectRegistered = RegisterProviderFactory(TEXT("Http"), [](FName Instance)
		                                                  { return MakeShared<Http::FProvider>(Instance, false); });
	}
}

void UnregisterHttpProviders()
{
	if (Http::bCatalogRegistered)
	{
		Http::bCatalogRegistered = false;
		UnregisterProviderFactory(TEXT("HttpCatalog"));
	}
	if (Http::bDirectRegistered)
	{
		Http::bDirectRegistered = false;
		UnregisterProviderFactory(TEXT("Http"));
	}
	if (Http::Ticker.IsValid())
	{
		FTSTicker::RemoveTicker(Http::Ticker);
		Http::Ticker.Reset();
	}
	const TArray<TSharedRef<Http::FOperation>> Remaining = MoveTemp(Http::Operations);
	for (const TSharedRef<Http::FOperation>& Operation : Remaining)
	{
		Operation->Shutdown();
	}
}
} // namespace Mod::Distribution
