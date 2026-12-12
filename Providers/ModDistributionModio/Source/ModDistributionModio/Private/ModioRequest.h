// Copyright (c) 2026 Nelaric Contributors
/** @file ModioRequest.h
 * @brief Coordinates one game-thread mod.io REST operation and its
 * cancellable HTTP and file work.
 */
#pragma once

#include "ModioCatalog.h"
#include "ModioPackage.h"

#include "Containers/Ticker.h"
#include "Interfaces/IHttpRequest.h"

/// Internal implementation of the Modio provider factory.
namespace Mod::Distribution::Modio
{
/** @brief A single operation owns a snapshot of the calling player's
 * session. Only one HTTP step is active at a time.
 */
class FOperation final : public TSharedFromThis<FOperation>
{
public:
	/** @brief Copies the request and takes the callbacks. Complete must be bound
	 * on entry.
	 * @param InComplete Callback for the terminal provider result.
	 * @param InProgress Callback for transferred byte counts.
	 * @param InRequest Provider operation and target listing.
	 */
	FOperation(const FModProviderRequest& InRequest, FProgress InProgress, FComplete InComplete);

	/** @brief Reads the configured instance, resolves authorization and starts
	 * the requested operation.
	 * @pre Called once on the game thread with a dispatcher's context.
	 * @validation Checks the API host, game, platform, authentication and
	 * protocol inputs before dispatch.
	 * @post Exactly one terminal delivery, including validation failure and
	 * cancellation.
	 * @param Context Player and provider data scoped to this request.
	 */
	void Start(const FProviderContext& Context);

	/** @brief Stops all further steps and delivers cancellation once. A
	 * completed operation is unaffected.
	 */
	void Cancel();

private:
	/** @brief Continuation invoked on the game thread with a successful
	 * response, valid for the call only.
	 */
	using FOnResponse = TFunction<void(const IHttpResponse&)>;
	/// API-only continuation with parsed JSON. A 204 supplies an empty object.
	using FOnJson = TFunction<void(const FJsonObject&)>;

	/** @brief Reads and validates the instance, refusing to forward credentials
	 * to arbitrary hosts.
	 * @param Context Player and provider data scoped to this request.
	 * @return True when all required provider settings are present.
	 */
	bool Configure(const FProviderContext& Context);
	/** @brief Attempts a previously consented Steam session for a logged-in
	 * local user, with a bounded ticket wait.
	 * @param LocalUserIndex Local account slot.
	 */
	void TrySteam(int32 LocalUserIndex);
	/** @brief Exchanges an encrypted ticket only once and never claims user
	 * consent.
	 * @param Ticket Platform authentication ticket valid for this request.
	 */
	void ExchangeSteam(const TArray<uint8>& Ticket);
	/// Starts a catalog, account or publication workflow after authorization.
	void Dispatch();
	/** @brief Creates a request for a relative API endpoint. Credentials are
	 * confined to this construction path.
	 * @param Path Filesystem path of the requested file or directory.
	 * @param Verb HTTP method for the operation.
	 */
	FHttpRequestRef Api(const TCHAR* Verb, const FString& Path) const;
	/** @brief Dispatches one HTTP step, translating transport and service errors
	 * before running Next.
	 * @param Http HTTP request owned by this transfer.
	 * @param Next Continuation after the current request completes.
	 */
	void Send(const FHttpRequestRef& Http, FOnResponse Next);
	/** @brief Requires a JSON object on successful non-empty API responses.
	 * Malformed replies end the operation.
	 * @param Http HTTP request owned by this transfer.
	 * @param Next Continuation after the current request completes.
	 */
	void SendApi(const FHttpRequestRef& Http, FOnJson Next);
	/** @brief Reports HTTP and mod.io status codes without echoing credentials
	 * or untrusted server messages.
	 * @param Response HTTP response received from the service.
	 */
	void HttpFailure(const IHttpResponse& Response);
	/** @brief Binds byte progress for a ZIP transfer. Offset is the first byte
	 * in this request, Prefix excludes MIME framing.
	 * @param Http HTTP request owned by this transfer.
	 * @param Offset Byte offset into the upload stream.
	 * @param Prefix Prefix of the resource name or path.
	 * @param Total Total count reported by the source when available.
	 */
	void Track(const FHttpRequestRef& Http, int64 Offset, int64 Total, int64 Prefix = 0);
	/// Resolves a game and, when authenticated, the current mod.io account.
	void CheckConnection();
	/** @brief Fetches a game-scoped page, including the current account filter
	 * for subscriptions.
	 */
	void Browse();
	/** @brief Resolves an explicit item ID or an exact searchable GUID. A
	 * missing publish target starts creation.
	 */
	void Resolve();
	/** @brief Validates the target against the request and selects the
	 * item-level operation.
	 * @param Profile Author or release metadata.
	 */
	void Select(const FJsonObject& Profile);
	/** @brief Reads an approved history page or resolves a specific release for
	 * details or download.
	 */
	void Versions();
	/** @brief Fetches the fresh binary URL with an independent anonymous request
	 * and commits only a complete ZIP.
	 */
	void Download();
	/** @brief Subscribes or unsubscribes the current account. The dispatcher
	 * controls dependency policy.
	 */
	void ChangeSubscription();

	/** @brief Checks publication inputs and starts asynchronous ZIP preparation
	 * before any profile mutation.
	 */
	void Publish();
	/** @brief Fetches the required creation logo from an explicit source, or
	 * updates an existing profile.
	 */
	void PrepareProfile();
	/** @brief Submits the profile using a creation logo or an edit form.
	 * Preserves the remote ID on later failure.
	 * @param Logo Image data for the listing.
	 */
	void SaveProfile(TArray<uint8> Logo);
	/// Starts a direct upload or creates an upload session for a multi-part ZIP.
	void StartUpload();
	/// Schedules one bounded worker read at the acknowledged ZIP offset.
	void ReadPart();
	/** @brief Sends raw bytes with Content-Range, advancing only after a
	 * matching acknowledgement.
	 * @param Bytes Data buffer for this operation.
	 */
	void PutPart(TArray<uint8> Bytes);
	/** @brief Completes a multipart session and waits for asynchronous
	 * processing if needed.
	 */
	void CompleteUpload();
	/** @brief Polls for the current session with a finite retry budget, then
	 * attaches the file.
	 */
	void WaitForUpload();
	/** @brief Publishes the release with either the supplied single ZIP part or
	 * a completed upload ID.
	 * @param Bytes Data buffer for this operation.
	 */
	void AddFile(TArray<uint8> Bytes);

	/** @brief Delivers one resolved listing, with the exact staging destination
	 * on a successful download.
	 */
	void Succeed();
	/** @brief Delivers a stable error code, optional user action and any already
	 * committed publication.
	 * @param ActionUrl Official destination for required user action.
	 * @param Code Stable error category.
	 * @param Message Diagnostic suitable for display by the host.
	 */
	void Fail(FName Code, FString Message, FString ActionUrl = FString());
	/** @brief Closes resources and revokes cancellation before the potentially
	 * reentrant user callback.
	 * @param Result Operation outcome or completed scan.
	 */
	void Finish(FModProviderResult Result);

	/// Copied operation parameters, including the single caller-owned file path.
	FModProviderRequest Request;
	/// Optional game-thread wire-byte reporting.
	FProgress Progress;
	/** @brief Moved out on terminal delivery. Its presence is the authoritative
	 * pending state.
	 */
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
	/** @brief Per-operation bearer token. Never persisted or used for binary or
	 * preview requests.
	 */
	FString AccessToken;
	/// Canonical target for the X-Modio-Platform header.
	FString Platform;
	/** @brief Optional X-Modio-Portal header. Steam enables linked-account
	 * lookup in Auto mode.
	 */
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
	/** @brief Last byte count reported to the caller. Late and repeated progress
	 * events are ignored.
	 */
	int64 Reported = -1;
	/// Number of ZIP bytes acknowledged by completed part requests.
	int64 Uploaded = 0;
	/// Remaining processing polls before reporting a timeout.
	int32 PollsLeft = 60;
};
} // namespace Mod::Distribution::Modio
