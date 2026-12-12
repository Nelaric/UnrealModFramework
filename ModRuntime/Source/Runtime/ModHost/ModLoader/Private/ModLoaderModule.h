// Copyright (c) 2026 Nelaric Contributors
/** @file ModLoaderModule.h
 * @brief Holds process mounts and coordinates load completion and PIE.
 * @details Private implementation of the ModLoader module.
 */
#pragma once

#include "Async/Future.h"
#include "Containers/Queue.h"
#include "Containers/Ticker.h"
#include "ModDirectoryWatch.h"
#include "ModLoader.h"
#include "ModPackageIdentity.h"
#include "ModPackageMount.h"

#if WITH_EDITOR
#include "Templates/Atomic.h"
#endif

/// Diagnostics for package loading, mounting and session completion.
DECLARE_LOG_CATEGORY_EXTERN(LogModLoader, Log, All);

namespace Mod::Loader
{
/// Owns the process mounts. GameInstances pin packages through session leases.
class FModLoaderModule final : public IModLoaderModule
{
public:
	/// Installs process or PIE callbacks before loading Mods.
	void StartupModule() override;

	/// Stops new work and drains the directory watcher.
	void ShutdownModule() override;

	/** @brief Reports whether the loader supports dynamic reloading.
	 * @return False because mounts and native images need a stable module.
	 */
	bool SupportsDynamicReloading() override;

	/// @copydoc IModLoaderModule::LoadPackage(const FString&,const FLoadPolicy&)
	FLoadResult LoadPackage(const FString& Path, const FLoadPolicy& Policy) override;

	/** @brief Loads one archive from a borrowed byte range.
	 * @param Data Complete archive bytes valid and stable through return.
	 * @param Policy Admission rules applied to the archive.
	 * @return A terminal result with no physical path.
	 */
	FLoadResult LoadPackage(TConstArrayView<uint8> Data, const FLoadPolicy& Policy) override;

	/// @copydoc IModLoaderModule::LoadPackage(FArchive&,const FLoadPolicy&)
	FLoadResult LoadPackage(FArchive& Archive, const FLoadPolicy& Policy) override;

	/// @copydoc IModLoaderModule::LoadDirectory
	TArray<FLoadResult> LoadDirectory(const FString& Directory, const FLoadPolicy& Policy) override;

	/// @copydoc IModLoaderModule::GetMountedPackages
	TArray<FMountedPackage> GetMountedPackages() const override;

	/// @copydoc IModLoaderModule::PinMountedPackage
	TSharedPtr<const FMountedPackage> PinMountedPackage(const FString& ModId) override;

	/// @copydoc IModLoaderModule::GetStartupResults
	TArray<FLoadResult> GetStartupResults() const override;

	/// @copydoc IModLoaderModule::HasCompletedStartup
	bool HasCompletedStartup() const override;

	/// @copydoc IModLoaderModule::GetContentPreparationProgress
	FContentPreparationProgress GetContentPreparationProgress() const override;

	/// @copydoc IModLoaderModule::PinPackageSession
	TSharedRef<const FPackageSessionLease> PinPackageSession() override;

	/// @copydoc IModLoaderModule::IsRestartRequired
	bool IsRestartRequired() const override;

	/// @copydoc IModLoaderModule::RequireRestart
	void RequireRestart(const FString& Reason) override;

	/** @brief Reports PIE activity while load completions may be queued.
	 * @return True while an editor play session is active.
	 */
	bool IsPIEActive() const;

#if WITH_EDITOR
	/// True only while delivering a result from the still-active PIE session.
	bool IsCurrentPIECompletion() const;

	/// Copies startup results for the active PIE session.
	TArray<FLoadResult> GetPIEStartupResults() const;
#endif

	/// @copydoc IModLoaderModule::LoadPackageSet
	TArray<FLoadResult> LoadPackageSet(const TArray<FString>& Paths, const FLoadPolicy& Policy) override;

	/// @copydoc IModLoaderModule::BeginProfileLoad
	bool BeginProfileLoad(const TArray<FString>& Paths, const FLoadPolicy& Policy,
	                      TArray<FLoadResult>& Results) override;

	/// @copydoc IModLoaderModule::CancelProfileLoad
	void CancelProfileLoad() override;

	/// @copydoc IModLoaderModule::RequestUnload
	bool RequestUnload(const FString& ModId, FString& Error) override;

private:
	friend FGuid Private::FindMountedGuid(const FString& ModId);

	/// Owns a portable build across frames without borrowing the caller's archive.
	struct FContentBatch;
	/// Owns the results of a load until its Game Thread callback is delivered.
	struct FDeferredCompletion
	{
		/// Caller or automatic operation that initiated the load.
		ELoadOrigin Origin = ELoadOrigin::Manual;
		/// Absolute source path reported to listeners, empty for borrowed input.
		FString Path;
		/// Snapshot valid after the loading call returns.
		TArray<FLoadResult> Results;
		/// Originating PIE session, or zero outside PIE.
		uint64 PIESession = 0;
	};

	/// Keeps engine registrations until both references and mounts are released.
	struct FMountedRecord
	{
		/// Admitted metadata returned to GameInstances.
		FMountedPackage Package;
		/// Shared copy retained by GameInstances until their Worlds drain.
		TSharedPtr<const FMountedPackage> Lease;
		/// Registrations that must be released to unmount the package.
		Private::FMountedResources Resources;
		/// Physical archive watched for removal. Empty for a borrowed source.
		FString SourcePath;
		/// Provisional mounts remain unavailable until batch publication.
		bool bPendingCommit = true;
		/// Set before notifying listeners, including during PIE shutdown.
		bool bUnloadNotified = false;
		/// Hides a departed source until release is possible.
		bool bSourceRemoved = false;

		/** @brief Checks whether new sessions can use this mount.
		 * @return True before removal or unload notification is recorded.
		 */
		bool IsAvailableForSessions() const
		{
			return !bPendingCommit && !bUnloadNotified && !bSourceRemoved;
		}
	};

	/** @brief Publishes a manual result after the load guard is released.
	 * @param Path Absolute physical path, empty for borrowed input.
	 * @param Archive Borrowed reader for this call, null for a physical file.
	 * @param Policy Host selection, grants and compatibility requirements.
	 * @return Load outcome, including the diagnostic on failure.
	 */
	FLoadResult LoadPackageImpl(FString Path, FArchive* Archive, const FLoadPolicy& Policy);

	/** @brief Prepares a batch under one deadline and reports it in scan order.
	 * @param Directory Directory to scan for archives.
	 * @param Policy Host selection, grants and compatibility requirements.
	 * @param ExplicitPaths Null scans Directory. A non-null list requests only
	 * the supplied paths.
	 * @param Origin Identifies the owner of any deferred asset preparation.
	 * @return Load outcomes in scan order, or empty for a deferred operation.
	 */
	TArray<FLoadResult> LoadBatch(const FString& Directory, const FLoadPolicy& Policy,
	                              const TArray<FString>* ExplicitPaths, ELoadOrigin Origin);

	/** @brief Starts legacy directory discovery only when no management source
	 * supplies the startup set.
	 * @param Directory Absolute directory containing the package files.
	 * @param Policy Host package selection and admission settings.
	 * @return Per-file load results or the initial scan error.
	 */
	TArray<FLoadResult> LoadLocalStartupPackages(const FString& Directory, const FLoadPolicy& Policy);

	/** @brief Check selected hard dependencies before accepting an explicit
	 * removal.
	 * @param Error Diagnostic populated when the operation fails.
	 * @param ModId Canonical GUID digits or legacy package key.
	 * @return True if removal would break a hard dependency.
	 */
	bool HasRequiredConsumer(const FString& ModId, FString& Error) const;

	/** @brief Extensions cannot leave a live game-instance selection.
	 * @param Record Typed document being transferred.
	 * @return True when a session or package still owns the mount.
	 */
	bool HasActiveLeases(const FMountedRecord& Record) const;

	/** @brief Releases engine resources after the last lease drains. No new
	 * leases can be created at this point.
	 * @param Error Diagnostic populated when the operation fails.
	 * @param ModId Canonical GUID digits or legacy package key.
	 * @return True when the mount was released.
	 */
	bool ReleaseWithdrawnPackage(const FString& ModId, FString& Error);

	/** @brief Applies host admission policy before updating package metadata.
	 * @param Policy Host selection, grants and compatibility requirements.
	 * @param Result Prepared package and its mutable admission outcome.
	 * @return True when the host admits the package.
	 */
	bool AdmitPackage(const FLoadPolicy& Policy, FLoadResult& Result);

	/** @brief Admits a complete batch and resolves one candidate per Mod ID.
	 * @param Loads Archive preparations, moved out for deferred completion.
	 * @param Policy Host selection, grants and compatibility requirements.
	 * @param Origin Manual loads wait for the build before returning.
	 * @param Directory Physical source directory reported for automatic loads.
	 * @param Deadline Absolute end of the original preparation budget.
	 * @pre Called under the Game Thread loader reentry guard.
	 * @return A plan diagnostic, or empty on success or deferred completion.
	 * @failure A failed mount rolls back only mounts created by this batch.
	 */
	FString CommitPackages(TArray<Private::FPackageLoad>& Loads, const FLoadPolicy& Policy, ELoadOrigin Origin,
	                       const FString& Directory, double Deadline);

	/** @brief Runs the selected portable builds before the first mount.
	 * @param Loads Admitted inputs, transferred to the worker batch if deferred.
	 * @param Order Selected indices into Loads, in dependency order.
	 * @param Origin Operation that owns the final result.
	 * @param Directory Source reported at asynchronous completion.
	 * @param Deadline Shared absolute deadline including archive verification.
	 * @pre Called on the game thread under the load guard after plan resolution.
	 * @return Plan error, or empty after immediate commit or worker dispatch.
	 * @failure No package is mounted when a portable build fails.
	 */
	FString PrepareAndMount(TArray<Private::FPackageLoad>& Loads, TArray<int32>&& Order, ELoadOrigin Origin,
	                        const FString& Directory, double Deadline);

	/** @brief Consumes finished work or retires an expired batch.
	 * @param Batch Admitted content and its worker results.
	 * @pre Run under the game-thread load guard.
	 * @validation Rechecks source observations, session state and the deadline.
	 * @return A plan diagnostic if the batch could not commit, otherwise empty.
	 */
	FString FinishPreparation(FContentBatch& Batch);

	/// Polls automatic preparations and publishes at most one completion per tick.
	void TickContentPreparation();

	/// Withdraws this session's pending batch without waiting for the worker.
	void CancelContentPreparation();

	/// Drains workers before engine services and the thread pool are torn down.
	void ShutdownPreparation();

	/** @brief Collects original-order results and any batch diagnostic.
	 * @param Loads Completed records. Their results are consumed.
	 * @param Directory Scan path for an optional plan diagnostic.
	 * @param PlanError Error to append, or empty for per-file results only.
	 * @return Owned results ready to publish.
	 */
	static TArray<FLoadResult> TakeLoadResults(TArrayView<Private::FPackageLoad> Loads, const FString& Directory,
	                                           FString PlanError);

	/** @brief Commits in plan order and classifies duplicate results.
	 * @param MountOrder Indices of new archives in resolved dependency order.
	 * @param Loads All archive preparations and their mutable outcomes.
	 * @param Budget Shared deadline and cancellation for every new mount.
	 * @return Plan diagnostic, or an empty string on success.
	 */
	FString MountInDependencyOrder(TConstArrayView<int32> MountOrder, TArrayView<Private::FPackageLoad> Loads,
	                               Private::FPreparationBudget Budget);

	/** @brief Unwinds this batch's new mounts in reverse dependency order.
	 * @param NewMounts Mounts created by the batch, in commit order.
	 * @param PlanError Diagnostic copied to the affected load outcomes.
	 */
	void RollBackMounts(TConstArrayView<Private::FPackageLoad*> NewMounts, const FString& PlanError);

	/** @brief Delivers or queues a load completion on the Game Thread.
	 * @param Origin Operation that initiated the load.
	 * @param Path Source path reported to listeners.
	 * @param Results Load outcomes to deliver or copy to the queue.
	 */
	void PublishCompletion(ELoadOrigin Origin, const FString& Path, TConstArrayView<FLoadResult> Results);

	/** @brief Exposes the origin PIE session during a completion broadcast.
	 * @param Origin Operation that initiated the load.
	 * @param Path Source path reported to listeners.
	 * @param Results Load outcomes to broadcast.
	 * @param PIESession Originating PIE session ID, or zero outside PIE.
	 */
	void DispatchCompletion(ELoadOrigin Origin, const FString& Path, TConstArrayView<FLoadResult> Results,
	                        [[maybe_unused]] uint64 PIESession);

	/** @brief Processes removals, watched loads and queued notifications.
	 * @return True to keep the Game Thread ticker registered.
	 */
	bool TickCompletions(float);

	/// Consumes prepared archive changes on the Game Thread.
	void TickWatchedDirectory();

	/** @brief Marks a mount before delivering its unload notification.
	 * @param Record Active mount whose listeners will be notified once.
	 */
	void NotifyBeforeUnload(FMountedRecord& Record);

	/** @brief Releases registrations after package references have drained.
	 * @param Record Mount whose engine registrations will be released.
	 * @return True on release, or false when a restart is required.
	 */
	bool Unmount(FMountedRecord& Record);

	/** @brief Marks active mounts whose source archives have disappeared.
	 * @param RemovedSources Removed archive paths indexed by Mod ID.
	 */
	void UnloadRemovedSources(const TMap<FString, FString>& RemovedSources);

	/// Waits for package leases before notifying and releasing engine resources.
	void ReleaseRemovedPackages();

	/// Stops watching and sends unload notifications while content is live.
	void NotifySessionEnding();

	/** @brief Notifies mounts before World resources are released on exit.
	 * @param World World entering teardown.
	 */
	void BeginGameShutdown(UWorld* World);

	/** @brief Checks whether the current session can mount Mods.
	 * @return True in a game process or active PIE outside commandlets.
	 */
	bool CanMountInCurrentSession() const;

	/** @brief Checks thread, reentry and session admission before policy.
	 * @param Policy Host load policy to validate.
	 * @param Result Receives the reason for a rejected load.
	 * @return True when the load is admissible.
	 */
	bool CanLoad(const FLoadPolicy& Policy, FLoadResult& Result) const;

	/** @brief Rechecks the host session and mounts a prepared archive.
	 * @param Prepared Archive preparation to commit.
	 * @param Result Admitted package and its mutable mount outcome.
	 * @param Budget Deadline and cancellation to check before touching UE.
	 */
	void Commit(const Private::FPreparedPackage& Prepared, FLoadResult& Result, Private::FPreparationBudget Budget);

	/** @brief Scans the installed Mod directory and publishes the startup results.
	 * @pre Called at game startup or when a PIE session begins.
	 */
	void LoadAtStartup();

	/** @brief Publishes startup readiness and one completion after mounting.
	 * @param Directory Startup source reported to listeners.
	 * @param Results Terminal results for the current process or PIE session.
	 * @pre Run outside the loader reentry guard on the game thread.
	 */
	void CompleteStartup(const FString& Directory, const TArray<FLoadResult>& Results);

	/** @brief Logs archive results and batch diagnostics.
	 * @param Results Load outcomes to report.
	 */
	static void LogLoadResults(TConstArrayView<FLoadResult> Results);

#if WITH_EDITOR
	/// Loads packages after the previous PIE session releases its mounts.
	void BeginPIE(bool bSimulating);

	/// Withdraws PIE admission immediately and queues cleanup once leases drain.
	void EndPIE(bool);

	/// Notifies mounts before the editor begins releasing World resources.
	void PrePIEEnded(bool);

	/// Retries queued cleanup after the editor shuts down PIE.
	void ShutdownPIE(bool);

	/// Releases mounts after the PIE Worlds drop their package leases.
	bool CleanupPIE();

	/// Starts a new package session for a playable PIE run.
	FDelegateHandle BeginPIEHandle;
	/// Receives the last callback while departing PIE mods can use content.
	FDelegateHandle PrePIEEndedHandle;
	/// Clears the active PIE identity and queues pending mount release.
	FDelegateHandle EndPIEHandle;
	/// Retries release after the playable PIE session exits.
	FDelegateHandle ShutdownPIEHandle;
	/// Results visible to GameInstances joining the current PIE run.
	TArray<FLoadResult> PIEStartupResults;
	/// Zero outside PIE. Workers read the ID to tag deferred completions.
	TAtomic<uint64> ActivePIESession{0};
	/// Monotonic source of PIE identities, written on the Game Thread.
	uint64 LastPIESession = 0;
	/// Origin session of the completion currently executing callbacks.
	uint64 DispatchingPIESession = 0;
	/// Set by EndPIE while mounts may still have World leases.
	bool bPIECleanupQueued = false;
#endif

	/// Scans the configured directory once the game process is ready.
	FDelegateHandle StartupHandle;
	/// Observes engine exit before mounted content is destroyed.
	FDelegateHandle WorldTearDownHandle;
	/// Schedules watch processing and Game Thread notifications.
	FTSTicker::FDelegateHandle CompletionTicker;
	/// Drains the preparation workers before engine resource shutdown.
	FDelegateHandle PreparationExitHandle;
	/// Active automatic build. Its dependency plan is immutable until completion.
	TSharedPtr<FContentBatch, ESPMode::ThreadSafe> PendingContent;
	/// Cancelled workers still releasing owned buffers, drained before shutdown.
	TArray<TFuture<void>> RetiredWorkers;
	/// Prepares stable archives off-thread while the process accepts loads.
	Private::FModDirectoryWatch DirectoryWatch;
	/// Avoid reloading an explicitly withdrawn Mod during legacy discovery.
	TSet<FString> WatchExclusions;
	/// Admission policy captured when the startup watcher is armed.
	FLoadPolicy WatchPolicy;
	/// Shared while a GameInstance holds the admitted package set.
	TSharedPtr<const FPackageSessionLease> SessionLease = MakeShared<FPackageSessionLease>();
	/// Remembers deferred extension archives until the final lease ends.
	bool bRescanWhenSessionEnds = false;
	/// Records publication of startup results, including a failed scan.
	bool bCompletedStartup = false;
	/// Latest startup results for GameInstances that attach after publication.
	TArray<FLoadResult> StartupResults;
	/// Owns registered archives and engine resources until safe release.
	TMap<FString, FMountedRecord> Mounted;
	/// Accepts results from any caller and delivers them on the Game Thread.
	TQueue<FDeferredCompletion, EQueueMode::Mpsc> DeferredCompletions;
	/// Blocks reentrant mount changes during loads, callbacks and release.
	bool bLoading = false;
	/// Defers nested or concurrent load completion notifications.
	bool bBroadcasting = false;
	/// Sticky after incomplete release or mount failure. Blocks new loads.
	bool bNeedsRestart = false;
};
} // namespace Mod::Loader
