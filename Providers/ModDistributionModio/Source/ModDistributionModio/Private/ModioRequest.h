// Copyright (c) 2026 Nelaric Contributors
/** @file ModioRequest.h
 * @brief Coordinates one game-thread mod.io REST operation and its cancellable HTTP and file work.
 */
#pragma once

#include "ModioCatalog.h"
#include "ModioPackage.h"

#include "Containers/Ticker.h"
#include "Interfaces/IHttpRequest.h"

/// Internal implementation of the Modio provider factory.
namespace Mod::Distribution::Modio
{
/// A single operation owns a snapshot of the calling player's session. Only one HTTP step is active at a time.
class FOperation final : public TSharedFromThis<FOperation>
{
public:
	/// Copies the request and takes the callbacks. Complete must be bound on entry.
	FOperation(const FModProviderRequest& InRequest, FProgress InProgress, FComplete InComplete);

	/** @brief Reads the configured instance, resolves authorization and starts the requested operation.
	 * @pre Called once on the game thread with a dispatcher's context.
	 * @validation Checks the API host, game, platform, authentication and protocol inputs before dispatch.
	 * @post Exactly one terminal delivery, including validation failure and cancellation.
	 */
	void Start(const FProviderContext& Context);

	/// Stops all further steps and delivers cancellation once. A completed operation is unaffected.
	void Cancel();

private:
	/// Continuation invoked on the game thread with a successful response, valid for the call only.
	using FOnResponse = TFunction<void(const IHttpResponse&)>;
	/// API-only continuation with parsed JSON. A 204 supplies an empty object.
	using FOnJson = TFunction<void(const FJsonObject&)>;

	/// Reads and validates the instance, refusing to forward credentials to arbitrary hosts.
	bool Configure(const FProviderContext& Context);
	/// Attempts a previously consented Steam session for a logged-in local user, with a bounded ticket wait.
	void TrySteam(int32 LocalUserIndex);
	/// Exchanges an encrypted ticket only once and never claims user consent.
	void ExchangeSteam(const TArray<uint8>& Ticket);
	/// Starts a catalog, account or publication workflow after authorization.
	void Dispatch();
	/// Creates a request for a relative API endpoint. Credentials are confined to this construction path.
	FHttpRequestRef Api(const TCHAR* Verb, const FString& Path) const;
	/// Dispatches one HTTP step, translating transport and service errors before running Next.
	void Send(const FHttpRequestRef& Http, FOnResponse Next);
	/// Requires a JSON object on successful non-empty API responses. Malformed replies end the operation.
	void SendApi(const FHttpRequestRef& Http, FOnJson Next);
	/// Reports HTTP and mod.io status codes without echoing credentials or untrusted server messages.
	void HttpFailure(const IHttpResponse& Response);
	/// Binds byte progress for a ZIP transfer. Offset is the first byte in this request, Prefix excludes MIME framing.
	void Track(const FHttpRequestRef& Http, int64 Offset, int64 Total, int64 Prefix = 0);
	/// Resolves a game and, when authenticated, the current mod.io account.
	void CheckConnection();
	/// Fetches a game-scoped page, including the current account filter for subscriptions.
	void Browse();
	/// Resolves an explicit item ID or an exact searchable GUID. A missing publish target starts creation.
	void Resolve();
	/// Validates the target against the request and selects the item-level operation.
	void Select(const FJsonObject& Profile);
	/// Reads an approved history page or resolves a specific release for details or download.
	void Versions();
	/// Fetches the fresh binary URL with an independent anonymous request and commits only a complete ZIP.
	void Download();
	/// Subscribes or unsubscribes the current account. The dispatcher controls dependency policy.
	void ChangeSubscription();

	/// Checks publication inputs and starts asynchronous ZIP preparation before any profile mutation.
	void Publish();
	/// Fetches the required creation logo from an explicit source, or updates an existing profile.
	void PrepareProfile();
	/// Submits the profile using a creation logo or an edit form. Preserves the remote ID on later failure.
	void SaveProfile(TArray<uint8> Logo);
	/// Starts a direct upload or creates an upload session for a multi-part ZIP.
	void StartUpload();
	/// Schedules one bounded worker read at the acknowledged ZIP offset.
	void ReadPart();
	/// Sends raw bytes with Content-Range, advancing only after a matching acknowledgement.
	void PutPart(TArray<uint8> Bytes);
	/// Completes a multipart session and waits for asynchronous processing if needed.
	void CompleteUpload();
	/// Polls for the current session with a finite retry budget, then attaches the file.
	void WaitForUpload();
	/// Publishes the release with either the supplied single ZIP part or a completed upload ID.
	void AddFile(TArray<uint8> Bytes);

	/// Delivers one resolved listing, with the exact staging destination on a successful download.
	void Succeed();
	/// Delivers a stable error code, optional user action and any already committed publication.
	void Fail(FName Code, FString Message, FString ActionUrl = FString());
	/// Closes resources and revokes cancellation before the potentially reentrant user callback.
	void Finish(FModProviderResult Result);

	/// Copied operation parameters, including the single caller-owned file path.
	FModProviderRequest Request;
	/// Optional game-thread wire-byte reporting.
	FProgress Progress;
	/// Moved out on terminal delivery. Its presence is the authoritative pending state.
	FComplete Complete;
	/// Configured source instance, independent of the mod.io game identifier.
	FName Provider;
	/// Decimal game ID from the instance section.
	FString GameId;
	/// Official game-specific v1 API root without a trailing slash.
	FString BaseUrl;
	/// Account and consent links for the selected environment.
	FString Website;
	/// Public application key for unauthenticated calls.
	FString ApiKey;
	/// Per-operation bearer token. Never persisted or used for binary or preview requests.
	FString AccessToken;
	/// Canonical target for the X-Modio-Platform header.
	FString Platform;
	/// Optional X-Modio-Portal header. Steam enables linked-account lookup in Auto mode.
	FString Portal;
	/// Optional project logo path used for creation when no preview is supplied.
	FString LogoPath;
	/// Path to the current game's mod collection.
	FString ModsPath;
	/// Resolved profile or selected release, including its remote ID.
	FModListing Item;
	/// Weak to avoid a cycle with the active HTTP completion delegate.
	TWeakPtr<IHttpRequest, ESPMode::ThreadSafe> Active;
	/// Ticket deadline or upload processing delay. Both are single-shot.
	FTSTicker::FDelegateHandle Timer;
	/// Response sink shared with the HTTP thread during download.
	TSharedPtr<FPackageDownload> Sink;
	/// ZIP source shared with one sequential background reader.
	TSharedPtr<FPackageUpload> Source;
	/// Canonical targets to submit with a release.
	TArray<FString> Targets;
	/// Serialized per-release metadata shared by the two publication requests.
	FString Blob;
	/// Empty until a profile create or edit has been acknowledged.
	FString PublishedId;
	/// Server-generated multipart session ID, empty for direct uploads.
	FString UploadId;
	/// ZIP wire length of the active transfer, zero outside of package transfers.
	int64 TransferTotal = 0;
	/// Last byte count reported to the caller. Late and repeated progress events are ignored.
	int64 Reported = -1;
	/// Number of ZIP bytes acknowledged by completed part requests.
	int64 Uploaded = 0;
	/// Remaining processing polls before reporting a timeout.
	int32 PollsLeft = 60;
};
} // namespace Mod::Distribution::Modio
