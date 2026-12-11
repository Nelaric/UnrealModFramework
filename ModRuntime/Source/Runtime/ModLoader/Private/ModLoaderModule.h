// Copyright (c) 2026 Nelaric Contributors
/** @file ModLoaderModule.h
 * @brief Holds process mounts and coordinates load completion and PIE.
 * @details Private implementation of the ModLoader module.
 */
#pragma once

#include "Containers/Queue.h"
#include "Containers/Ticker.h"
#include "ModDirectoryWatch.h"
#include "ModLoader.h"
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

	/// Process mounts and native images require a stable module.
	bool SupportsDynamicReloading() override;

	/// @copydoc IModLoaderModule::LoadPackage
	FLoadResult LoadPackage(const FString& Path, const FLoadPolicy& Policy) override;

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

	/// @copydoc IModLoaderModule::PinPackageSession
	TSharedRef<const FPackageSessionLease> PinPackageSession() override;

	/// @copydoc IModLoaderModule::IsRestartRequired
	bool IsRestartRequired() const override;

	/// @copydoc IModLoaderModule::RequireRestart
	void RequireRestart(const FString& Reason) override;

	/// May be polled while another thread queues a completion.
	bool IsPIEActive() const;

#if WITH_EDITOR
	/// True only while delivering a result from the still-active PIE session.
	bool IsCurrentPIECompletion() const;

	/// Copies startup results for the active PIE session.
	TArray<FLoadResult> GetPIEStartupResults() const;
#endif

private:
	/// Owns the results of a load until its Game Thread callback is delivered.
	struct FDeferredCompletion
	{
		/// Caller or automatic operation that initiated the load.
		ELoadOrigin Origin = ELoadOrigin::Manual;
		/// Absolute source path reported to listeners.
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
		/// Archive used to distinguish a removal from a replacement.
		FString SourcePath;
		/// Set before notifying listeners, including during PIE shutdown.
		bool bUnloadNotified = false;
		/// Hides a departed source until release is possible.
		bool bSourceRemoved = false;

		/// True while new sessions may see or pin this mount.
		bool IsAvailableForSessions() const
		{
			return !bUnloadNotified && !bSourceRemoved;
		}
	};

	/// Prepares and admits an archive under the loader's reentry guard.
	FLoadResult LoadPackageImpl(const FString& Path, const FLoadPolicy& Policy);

	/// Prepares a batch under one deadline and reports results in scan order.
	TArray<FLoadResult> LoadDirectoryImpl(const FString& Directory, const FLoadPolicy& Policy, bool bStartup = false);

	/// Applies host admission policy before updating the package metadata.
	bool AdmitPackage(const FLoadPolicy& Policy, FLoadResult& Result);

	/** @brief Admits and mounts a batch in resolved dependency order.
	 * @param Loads Archive preparations and their mutable load outcomes.
	 * @param Policy Host selection, grants and compatibility requirements.
	 * @pre Called under the Game Thread loader reentry guard.
	 * @return The batch diagnostic, or an empty string on plan success.
	 * @failure A failed mount rolls back only mounts created by this batch.
	 */
	FString CommitPackages(TArrayView<Private::FPackageLoad> Loads, const FLoadPolicy& Policy);

	/// Commits in plan order and classifies duplicate results after any rollback.
	FString MountInDependencyOrder(TConstArrayView<Private::FPackageLoad*> MountOrder,
	                               TArrayView<Private::FPackageLoad> Loads);

	/// Unwinds only mounts created by this batch, in reverse dependency order.
	void RollBackMounts(TConstArrayView<Private::FPackageLoad*> NewMounts, const FString& PlanError);

	/// Delivers a completed load or queues an owned copy for the Game Thread.
	void PublishCompletion(ELoadOrigin Origin, const FString& Path, TConstArrayView<FLoadResult> Results);

	/// Exposes the origin PIE session only for the duration of the broadcast.
	void DispatchCompletion(ELoadOrigin Origin, const FString& Path, TConstArrayView<FLoadResult> Results,
	                        [[maybe_unused]] uint64 PIESession);

	/// Processes removals, watched loads and a bounded batch of notifications.
	bool TickCompletions(float);

	/// Consumes prepared archive changes on the Game Thread.
	void TickWatchedDirectory();

	/// Marks the record first so reentry cannot notify twice.
	void NotifyBeforeUnload(FMountedRecord& Record);

	/// Releases engine registrations after package references have drained.
	bool Unmount(FMountedRecord& Record);

	/// Confirms each removal refers to the active mount before marking it.
	void UnloadRemovedSources(const TMap<FString, FString>& RemovedSources);

	/// Waits for package leases before notifying and releasing engine resources.
	void ReleaseRemovedPackages();

	/// Stops watching and sends unload notifications while content is live.
	void NotifySessionEnding();

	/// Notifies mounts on process exit before World resources are released.
	void BeginGameShutdown(UWorld* World);

	/// Checks whether the process or current PIE session accepts Mod loads.
	bool CanMountInCurrentSession() const;

	/// Checks thread, reentry and process admission before validating policy.
	bool CanLoad(const FLoadPolicy& Policy, FLoadResult& Result) const;

	/// Rechecks the host session after admission and mounts one prepared archive.
	void Commit(const Private::FPreparedPackage& Prepared, FLoadResult& Result);

	/** @brief Scans the installed Mod directory and publishes the startup results.
	 * @pre Called at game startup or when a PIE session begins.
	 */
	void LoadAtStartup();

	/// Reports the result for each archive or batch diagnostic.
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
	/// Prepares stable archives off-thread while the process accepts loads.
	Private::FModDirectoryWatch DirectoryWatch;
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
