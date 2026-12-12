// Copyright (c) 2026 Nelaric Contributors
/** @file WorkshopRequest.h
 * @brief Game-thread request execution for ModDistributionSteam.
 * @details The module owns requests through their final callback and any
 * outstanding Steam reads from a staged upload.
 */
#pragma once

#include "HAL/PlatformTime.h"
#include "WorkshopCallbacks.h"
#include "WorkshopTransfer.h"

namespace Mod::Distribution::Steam
{
/** @brief Owns a single operation for a fixed Steam user and application.
 * @pre All public calls run on the game thread.
 * @details Cancellation stops local work. Steam cannot retract a submitted
 * update, a subscription change or an already queued client download.
 */
class FWorkshopRequest final
{
public:
	/** @brief Copies the request and takes ownership of provider callbacks.
	 * @param InRequest Caller-specified operation, target and transfer path.
	 * @param InProgress Optional byte progress delegate.
	 * @param InComplete Terminal delegate, invoked at most once.
	 */
	FWorkshopRequest(const FModProviderRequest& InRequest, FProgress InProgress, FComplete InComplete);

	/** @brief Binds to the existing Steam login and starts asynchronous work.
	 * @param Context Current instance, configuration and requested identity.
	 * @param Instance Factory instance name.
	 * @pre Called once after the module has retained this request.
	 * @failure Reports configuration and target errors through completion.
	 */
	void Start(const FProviderContext& Context, FName Instance);

	/** @brief Delivers callbacks, reports progress and advances ready work.
	 * @return True once all resources can be released.
	 */
	bool Tick();

	/// Requests cancellation. A completed operation is unaffected.
	void Cancel();

	/// Ends pending work and joins any local copy before module unload.
	void Shutdown();

private:
	/// Maximum wait in seconds for each non-transfer call.
	static constexpr double CallTimeout = 90.0;

	/// Inactivity limit in seconds for Steam transfers and local I/O.
	static constexpr double TransferTimeout = 600.0;

	/// Only the active step may consume a Steam response or worker result.
	enum class EStep : uint8
	{
		Query,       ///< Catalog or target.
		Subscribe,   ///< SubscribeItem.
		Unsubscribe, ///< UnsubscribeItem.
		Download,    ///< DownloadItem.
		Copy,        ///< Deliver the archive.
		Confirm,     ///< Recheck the version.
		Stage,       ///< Isolate the source.
		Create,      ///< Allocate a new item.
		Submit       ///< SubmitItemUpdate.
	};

	/** @brief Associates a typed Steam call with its next processing step.
	 * @tparam TReply Result type expected from the call.
	 * @param Next Step consuming the reply.
	 * @param Call Handle returned by Steam.
	 * @param Receiver Stable callback storage for this request.
	 * @failure Completes the request if Steam rejected the call.
	 */
	template <typename TReply>
	void Watch(EStep Next, SteamAPICall_t Call, TWorkshopCall<TReply>& Receiver)
	{
		if (Call == k_uAPICallInvalid)
		{
			Fail(TEXT("SteamCallFailed"), TEXT("Steam rejected the Workshop request before dispatch."));
			return;
		}
		Step = Next;
		Deadline = FPlatformTime::Seconds() + (Step == EStep::Submit ? TransferTimeout : CallTimeout);
		Receiver.Bind(Call);
	}

	/** @brief Selects the initial client or checks the bound session.
	 * @param Context Initial account and configuration, null on later ticks.
	 * @return True if the same Steam client is available.
	 * @failure Finishes before further work under another identity.
	 */
	bool BindSession(const FProviderContext* Context);

	/// Advances only the current step. A transition takes effect next tick.
	void Advance();

	/// Opens one Steam page, a GUID lookup or an exact item details query.
	void BeginQuery();

	/// Releases the current query once, including on cancellation.
	void ReleaseQuery();

	/** @brief Reads a completed page and selects the next operation.
	 * @param Reply Result copied from the registered Steam call.
	 * @failure Rejects foreign, missing or ambiguous targets.
	 */
	void QueryReady(const SteamUGCQueryCompleted_t& Reply);

	/** @brief Reads the requested slice, spanning Steam pages if necessary.
	 * @param Reply Successful result for the current search or user list.
	 */
	void ReadPage(const SteamUGCQueryCompleted_t& Reply);

	/** @brief Resolves and checks one target before use.
	 * @param Reply Successful exact ID or GUID query.
	 * @failure Rejects identity conflicts and unavailable versions.
	 */
	void ResolveTarget(const SteamUGCQueryCompleted_t& Reply);

	/// Starts the mutation or read selected by a resolved target.
	void DispatchTarget();

	/** @brief Completes a subscription operation for the selected item.
	 * @param Result Steam subscription response code.
	 * @param Id Published file ID returned by Steam.
	 */
	void SubscriptionReady(EResult Result, PublishedFileId_t Id);

	/// Chooses an installed item or requests a client-side download.
	void BeginDownload();

	/// Starts copying a ready, current folder installation.
	void CopyInstalledItem();

	/// Starts staging the caller's archive before any remote writes.
	void StageUpload();

	/// Creates a new item or edits the explicitly resolved existing item.
	void UploadReady();

	/// Configures and submits an update, retaining the staged content.
	void SubmitUpdate();

	/// Handles Steam publication status, including legal agreement prompts.
	void SubmissionReady();

	/// Samples byte progress without invoking callbacks from the worker.
	void ReportProgress();

	/** @brief Maps Steam errors to stable provider errors.
	 * @param Result Actual API result.
	 * @return True on success. Failure delivers the terminal callback.
	 */
	bool CheckResult(EResult Result);

	/** @brief Finishes with a stable error and optional user action.
	 * @param Code Machine-readable error identifier.
	 * @param Message Human-readable diagnostic.
	 * @param Action Optional Steam client or Workshop URL.
	 */
	void Fail(FName Code, FString Message, FString Action = {});

	/// Returns the resolved item or accumulated page on success.
	void Succeed();

	/** @brief Commits a single terminal callback before allowing reentry.
	 * @param Result Final data and any caller-owned file path.
	 * @post Only a submitted upload may retain staging until Steam replies.
	 */
	void Finish(FModProviderResult Result);

	/// Private request copy. No login token is retained.
	FModProviderRequest Request;

	/// Game-thread byte callback.
	FProgress Progress;

	/// Game-thread terminal callback, moved out before invocation.
	FComplete Complete;

	/// Provider instance stamped on every returned item.
	FName Provider;

	/// Borrowed host interface, rechecked on every game-thread tick.
	ISteamUGC* UGC = nullptr;

	/// Application selected by the host's Steam session.
	AppId_t AppId = k_uAppIdInvalid;

	/// User selected when this request began.
	CSteamID User;

	/// Exact remote handle, independent of the mod's GUID.
	PublishedFileId_t ItemId = k_PublishedFileIdInvalid;

	/// Last validated remote metadata or the submitted listing.
	FModListing Target;

	/// Owned query until ReleaseQuery.
	UGCQueryHandle_t Query = k_UGCQueryHandleInvalid;

	/// One-based page for Steam's fixed page size.
	uint32 SteamPage = 1;

	/// Caller page accumulated across SDK replies.
	FModProviderResult Page;

	/// True for multi-item searches and subscription lists.
	bool bBrowsing = false;

	/// Metadata validated before staging any upload.
	FPublication Publication;

	/// Handle used only for submitted update progress.
	UGCUpdateHandle_t Update = k_UGCUpdateHandleInvalid;

	/// Agreement prompt from CreateItem or SubmitItemUpdate.
	bool bNeedsAgreement = false;

	/// The worker owns its output until success transfers ownership.
	TUniquePtr<FWorkshopTransfer> Transfer;

	/// Active awaited operation.
	EStep Step = EStep::Query;

	/// Inactivity deadline in FPlatformTime seconds.
	double Deadline = 0;

	/// Last reported byte count, or -1 before the first sample.
	int64 LastBytes = -1;

	/// Last known size in bytes, or -1 before the first sample.
	int64 LastTotal = -1;

	/// Cancellation is consumed outside progress callbacks.
	bool bCancelled = false;

	/// Terminal guard set before handing control to caller code.
	bool bFinished = false;

	/// Query results, including the final download version check.
	TWorkshopCall<SteamUGCQueryCompleted_t> QueryCall;

	/// SubscribeItem result.
	TWorkshopCall<RemoteStorageSubscribePublishedFileResult_t> SubscribeCall;

	/// UnsubscribeItem result.
	TWorkshopCall<RemoteStorageUnsubscribePublishedFileResult_t> UnsubscribeCall;

	/// Allocation of a new published file ID.
	TWorkshopCall<CreateItemResult_t> CreateCall;

	/// Final publication acknowledgement.
	TWorkshopCall<SubmitItemUpdateResult_t> SubmitCall;

	/// Download broadcast filtered to this request's application and item.
	FWorkshopDownload Download;
};
} // namespace Mod::Distribution::Steam
