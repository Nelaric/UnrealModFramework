// Copyright (c) 2026 Nelaric Contributors
/** @file NexusOperation.h
 * @brief Private game-thread state shared by Nexus catalog, download and
 * author requests.
 */
#pragma once

#include "Async/Future.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Interfaces/IHttpRequest.h"
#include "ModProvider.h"

/** @brief Nexus API routes and website actions are separate from
 * unauthenticated storage transfers.
 */
namespace Mod::Distribution::Nexus
{
class FOperation;
class FPackageSink;
class FPackageSource;

/** @brief State shared by the module's factories. Never retains an account
 * credential between requests.
 */
struct FRuntime
{
	/** @brief Keeps operations alive even if the caller discards the
	 * cancellation function.
	 */
	TArray<TSharedRef<FOperation>> Active;

	/** @brief Earliest allowed API request in UTC, keyed by provider instance
	 * and runtime user.
	 */
	TMap<FString, FDateTime> RetryAt;

	/// Nexus numeric game IDs, resolved from game domains by the public API.
	TMap<FString, FString> GameIds;

	/// Prevents reentrant execution from completion callbacks during shutdown.
	bool bClosing = false;
};

/** @brief Reads a non-null child object without invoking the asserting JSON
 * accessors.
 * @return Null for a missing field or a value of another type.
 * @param Key Field name in the source object.
 * @param Parent Containing JSON object.
 */
TSharedPtr<FJsonObject> Object(const FJsonObject& Parent, const TCHAR* Key);

/** @brief Reads a string field, returning an empty string for a missing or
 * invalid value.
 * @param Key Field name in the source object.
 * @param Parent Containing JSON object.
 */
FString Field(const FJsonObject& Parent, const TCHAR* Key);

/** @brief Validates a canonical, positive, decimal Nexus identifier before
 * using it in a route.
 * @param Value Field value being read or written.
 * @return True for a valid Nexus identifier.
 */
bool IsId(const FString& Value);

/** @brief Accepts only HTTPS storage URLs supplied by the Nexus API, never
 * caller-provided mirrors.
 * @pre Url came from a successful API response.
 * @param Url Remote service address.
 * @return True if the URL is an accepted storage endpoint.
 */
bool IsStorageUrl(const FString& Url);

/** @brief Extracts the explicit UMF-GUID marker from author text. Missing
 * markers leave Out invalid.
 * @return False for malformed or conflicting markers.
 * @param Description Public description supplied by the author.
 * @param Out Destination for the decoded value or transferred bytes.
 */
bool ReadIdentity(const FString& Description, FGuid& Out);

/** @brief Owns one chain of Nexus HTTP requests and at most one outstanding
 * transfer.
 * @invariant Only the HTTP response stream writes on a worker thread. State
 * transitions, callbacks and cancellation run on the game thread. Removing
 * the operation from Active precedes completion.
 */
class FOperation final : public TSharedFromThis<FOperation>
{
public:
	/** @brief Snapshots the runtime request and borrows module state until
	 * completion.
	 * @pre The distribution runtime provides a completion callback and a full
	 * configuration section.
	 * @param InComplete Callback for the terminal provider result.
	 * @param InContext Account and provider snapshot for this request.
	 * @param InProgress Callback for transferred byte counts.
	 * @param InRequest Provider operation and target listing.
	 * @param InRuntime Runtime that owns the operation.
	 */
	FOperation(FRuntime& InRuntime, const FProviderContext& InContext, const FModProviderRequest& InRequest,
	           FProgress InProgress, FComplete InComplete);

	/** @brief Validates provider settings, target and transfer path before
	 * dispatch.
	 * @pre The operation is registered in Active.
	 * @failure Completes with an actionable error.
	 */
	void Start();

	/** @brief Stops pending work, closes the stream and reports cancellation
	 * exactly once.
	 */
	void Cancel();

private:
	/// Next stage after an API response with a validated data object.
	using FApiStep = void (FOperation::*)(const FJsonObject&);

	/// Storage responses are handled separately and never parsed as account data.
	using FStorageStep = void (FOperation::*)(const IHttpResponse&);

	/** @brief Sends an authenticated or public request to the fixed Nexus API
	 * origin.
	 * @pre Path is an internal route with validated identifiers. Body selects
	 * POST unless Verb overrides it.
	 * @failure Enforces rate limits and reports serialization failures before
	 * sending.
	 * @param Body HTTP message body.
	 * @param Next Continuation after the current request completes.
	 * @param Path Filesystem path of the requested file or directory.
	 * @param Verb HTTP method for the operation.
	 */
	void Api(const FString& Path, FApiStep Next, const TSharedPtr<FJsonObject>& Body = {}, const TCHAR* Verb = nullptr);

	/** @brief Starts one HTTP operation. A non-null StorageStep selects
	 * credential-free transport.
	 * @pre No other request is pending.
	 * @failure Completes on synchronous startup failure.
	 * @param Http HTTP request owned by this transfer.
	 * @param StorageStep Current upload or download phase.
	 */
	void Send(const FHttpRequestRef& Http, FStorageStep StorageStep = nullptr);

	/** @brief Routes a successful response or reports a transport, permissions
	 * or schema error.
	 * @validation Ignores stale callbacks and handles both HTTP and GraphQL
	 * failures.
	 * @param Http HTTP request owned by this transfer.
	 * @param Response HTTP response received from the service.
	 * @param StorageStep Current upload or download phase.
	 * @param bConnected Whether the transport succeeded.
	 */
	void OnResponse(FHttpRequestPtr Http, FHttpResponsePtr Response, bool bConnected, FStorageStep StorageStep);

	/** @brief Records server quota windows and translates HTTP errors to
	 * provider results.
	 * @return True only for a successful response that can be consumed by the
	 * next stage.
	 * @param Response HTTP response received from the service.
	 * @param bStorage Whether the request targets the storage service.
	 */
	bool AcceptStatus(const IHttpResponse& Response, bool bStorage);

	/** @brief Reports actual CDN bytes or cumulative multipart bytes for the
	 * current request only.
	 * @param Http HTTP request owned by this transfer.
	 * @param Received Bytes received from the service.
	 * @param Sent Bytes uploaded to the service.
	 */
	void OnProgress(FHttpRequestPtr Http, uint64 Sent, uint64 Received);

	/** @brief Detaches all outstanding work and transfers the result to the
	 * caller once.
	 * @param Result Operation outcome or completed scan.
	 */
	void Finish(FModProviderResult Result);

	/** @brief Completes without a file. Action is a public website URL, never a
	 * signed transfer URL.
	 * @param Action Requested operation.
	 * @param Code Stable error category.
	 * @param Message Diagnostic suitable for display by the host.
	 */
	void Fail(FName Code, const FString& Message, const FString& Action = {});

	/** @brief Returns the account authorization page for an absent or rejected
	 * runtime credential.
	 */
	void LoginRequired();

	/** @brief Returns the game or mod page, optionally selecting a particular
	 * file for user action.
	 * @param FileId Provider-local identifier of the file.
	 */
	FString Website(const FString& FileId = {}) const;

	/** @brief Returns one resolved listing, with a local path only for
	 * successful downloads.
	 */
	void Succeed();

	/** @brief Queries the configured game, reusing its ID except for explicit
	 * connection checks.
	 */
	void ResolveGame();

	/** @brief Validates the game domain response before caching its numeric ID.
	 * @param Data Bytes available for this transfer.
	 */
	void OnGame(const FJsonObject& Data);

	/** @brief Continues after a credential-required endpoint has accepted the
	 * runtime session.
	 * @param Data Bytes available for this transfer.
	 */
	void OnAccount(const FJsonObject& Data);

	/** @brief Searches a zero-based catalog page or resolves an explicit GUID in
	 * author text.
	 */
	void Search();

	/** @brief Parses search matches and requires a unique exact marker for
	 * GUID-only lookups.
	 * @param Data Bytes available for this transfer.
	 */
	void OnSearch(const FJsonObject& Data);

	/** @brief Dispatches a validated numeric mod ID to the catalog or author
	 * API.
	 */
	void ResolveItem();

	/** @brief Accepts only a matching game, item and non-conflicting GUID, then
	 * selects files if needed.
	 * @param Data Bytes available for this transfer.
	 */
	void OnDetails(const FJsonObject& Data);

	/** @brief Lists accessible versions or resolves the exact file requested for
	 * download.
	 * @failure Ambiguous or manual-only files return the website action without
	 * starting a transfer.
	 * @param Files Files associated with this release.
	 */
	void SelectFiles(const TArray<TSharedPtr<FJsonValue>>& Files);

	/** @brief Exchanges the selected game-scoped file ID and optional matching
	 * NXM grant for signed URLs.
	 * @param FileId Provider-local identifier of the file.
	 */
	void RequestLinks(const FString& FileId);

	/** @brief Starts streaming the preferred HTTPS mirror to a newly created
	 * request destination.
	 * @param Data Bytes available for this transfer.
	 */
	void OnLinks(const FJsonObject& Data);

	/** @brief Commits only a complete package with the expected wire length.
	 * @param Response HTTP response received from the service.
	 */
	void OnDownloaded(const IHttpResponse& Response);

	/** @brief Validates an existing page and resolves its main file or an empty
	 * file list.
	 * @param Data Bytes available for this transfer.
	 */
	void OnPublishTarget(const FJsonObject& Data);

	/** @brief Extracts the persistent file ID for a verified game-scoped main
	 * file version.
	 * @param Data Bytes available for this transfer.
	 */
	void OnMainVersion(const FJsonObject& Data);

	/** @brief Allows the first upload only if the page has no other file to
	 * update.
	 * @param Data Bytes available for this transfer.
	 */
	void OnPageFiles(const FJsonObject& Data);

	/** @brief Opens the requested package and asks Nexus for a multipart upload
	 * session.
	 */
	void CreateUpload();

	/** @brief Validates the upload ID, part layout and signed URLs before
	 * transmitting any bytes.
	 * @param Data Bytes available for this transfer.
	 */
	void OnUploadCreated(const FJsonObject& Data);

	/** @brief Sends one bounded part or completes the multipart object using
	 * server-issued ETags.
	 */
	void SendPart();

	/** @brief Transfers a prepared ZIP part once its background read completes.
	 * @param DeltaTime Seconds elapsed since the previous tick.
	 * @return True while the current upload part requires polling.
	 */
	bool PollPart(float DeltaTime);

	/** @brief Accepts the storage receipt before advancing the upload offset.
	 * @param Response HTTP response received from the service.
	 */
	void OnPart(const IHttpResponse& Response);

	/** @brief Checks for an embedded storage error before finalising the Nexus
	 * session.
	 * @param Response HTTP response received from the service.
	 */
	void OnAssembled(const IHttpResponse& Response);

	/** @brief Polls a pending session with a bounded delay or creates the
	 * requested file version.
	 * @param Data Bytes available for this transfer.
	 */
	void OnUploadState(const FJsonObject& Data);

	/** @brief Retrieves the pending session once. The next response decides
	 * whether another poll is needed.
	 * @param DeltaTime Seconds elapsed since the previous tick.
	 * @return True to continue waiting for processing.
	 */
	bool PollUpload(float DeltaTime);

	/** @brief Confirms publication before applying optional author metadata.
	 * @param Data Bytes available for this transfer.
	 */
	void OnPublished(const FJsonObject& Data);

	/** @brief Adds the explicit GUID to the current page without replacing the
	 * author's description.
	 * @param Data Bytes available for this transfer.
	 */
	void OnCurrentPage(const FJsonObject& Data);

	/** @brief Appends the supplied changelog at most once, then returns the
	 * accepted version.
	 * @param Data Bytes available for this transfer.
	 */
	void OnPageReady(const FJsonObject& Data);

	/** @brief Completes the author operation after a confirmed changelog append.
	 * @param Data Bytes available for this transfer.
	 */
	void OnChangelog(const FJsonObject& Data);

	/// Module-owned state, drained before the module releases it.
	FRuntime& Runtime;
	/// Runtime-supplied per-call identity, configuration section and credential.
	FProviderContext Context;
	/// Original query, file path and version selection.
	FModProviderRequest Request;
	/// Optional progress subscriber. May cancel the operation reentrantly.
	FProgress Progress;
	/// Moved out before invocation. An empty callback marks terminal state.
	FComplete Complete;
	/// The only cancellable in-flight HTTP request.
	FHttpRequestPtr Pending;
	/// Continuation for the current API route.
	FApiStep ApiStep = nullptr;
	/// Instance and user scope of the current quota.
	FString QuotaKey;
	/// Validated game slug from the provider section.
	FString Domain;
	/// Resolved mod and file metadata. Contains only public URLs.
	FModListing Item;
	/// Exclusive destination owner until a verified download is committed.
	TSharedPtr<FPackageSink> Sink;
	/// Reader for the local package uploaded in consecutive parts.
	TSharedPtr<FPackageSource> Source;
	/// Global Nexus mod ID used only for author routes.
	FString PageId;
	/// Persistent Nexus file ID. Empty for a page's first file.
	FString GroupId;
	/// Selected game-scoped main file version ID for publishing.
	FString MainVersionId;
	/// Ephemeral multipart upload session ID.
	FString UploadId;
	/// Presigned part URLs, in server order.
	TArray<FString> Parts;
	/// Presigned storage assembly URL.
	FString AssembleUrl;
	/// XML receipts supplied by storage, in the order of the uploaded parts.
	FString Receipts;
	/// Number of acknowledged parts.
	int32 PartIndex = 0;
	/// Maximum bytes per part specified by the upload session.
	int64 PartSize = 0;
	/// Deadline for the remote upload to become available.
	double ReadyDeadline = 0;
	/** @brief One in-flight package read. No HTTP callback accesses its mutable
	 * buffer until it is ready.
	 */
	TFuture<TArray<uint8>> PartRead;
	/** @brief Game-thread ticker for part preparation or delayed upload
	 * readiness queries.
	 */
	FTSTicker::FDelegateHandle Poll;
	/** @brief The original page lacked a GUID declaration and needs one for
	 * catalog lookups.
	 */
	bool bNeedsMarker = false;
	/** @brief A completed version must never be reported as safe to retry after
	 * a later metadata failure.
	 */
	bool bPublished = false;
};
} // namespace Mod::Distribution::Nexus
