// Copyright (c) 2026 Nelaric Contributors
/** @file ModDirectoryWatch.h
 * @brief Adapts directory notifications to the Mod loader.
 * @details Part of the ModLoader module.
 */
#pragma once

#include "Async/Future.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "ModDirectoryWatcher.h"
#include "ModPackageArchive.h"

/// Implements the loader's internal package, mount, and watch machinery.
namespace Mod::Loader::Private
{
/// Carries the watched package used by Mod loading and mounting.
struct FWatchedPackage
{
	/// Stores the load result used by the watched package.
	FLoadResult Result;
	/// Records the prepared selected for the watched package.
	FPreparedPackage Prepared;
};

/// Changes prepared from one snapshot of the watched directory.
struct FWatchedChanges
{
	/// Removed sources keyed by Mod ID. Verify the source before unmounting.
	TMap<FString, FString> RemovedSources;
	/// Archive preparations and failures to consume on the Game Thread.
	TArray<FWatchedPackage> Packages;
};

/** @brief Watches for stable archives and prepares them on a worker.
 * @par Threading
 * The Game Thread owns watch state. The worker gets a copied snapshot;
 * the caller consumes results and owns all mount changes.
 */
class FModDirectoryWatch
{
public:
	/** @brief Reconfigures the watched directory and cancels the previous scan.
	 * @param InDirectory In directory supplied for the current operation.
	 * @param InPolicy In policy supplied for the current operation.
	 */
	void Start(FString InDirectory, const FLoadPolicy& InPolicy);
	/** @brief Seeds observations so unchanged startup archives skip preparation.
	 * @param Paths Paths supplied for the current operation.
	 */
	void RecordStartupPaths(TConstArrayView<FString> Paths);
	/// Requests a full scan without postponing a pending scan.
	void RequestRescan();
	/// Stops watching and requests cancellation without waiting for the scan.
	void Stop();
	/// Stops watching and waits for the last worker to finish.
	void Shutdown();
	/** @brief Polls the watcher and schedules or consumes preparation.
	 * @param GetMountedSources Supplies current Mod IDs and source paths
	 * when a new scan is scheduled. The function is used synchronously.
	 * @return Completed changes, or an empty batch while no scan is ready.
	 */
	FWatchedChanges Tick(TFunctionRef<TMap<FString, FString>()> GetMountedSources);
	/** @brief Returns the directory associated with the mod directory watch.
	 * @return Reference to the directory.
	 */
	const FString& GetDirectory() const
	{
		return Directory;
	}

private:
	/// Provides observation support for Mod loading and mounting.
	struct FObservation
	{
		/// Filesystem location for path used by the observation.
		FString Path;
		/// Records the stat selected for the observation.
		FFileStatData Stat;
		/// Records the attempts left selected for the observation.
		int32 AttemptsLeft;
	};

	/// Provides scan support for Mod loading and mounting.
	struct FScan
	{
		/// Collection of observations tracked by the scan.
		TArray<FObservation> Observations;
		/// Records the changes selected for the scan.
		FWatchedChanges Changes;
		/// Flag consulted when handling needs another scan in the scan.
		bool bNeedsAnotherScan = false;
	};

	/** @brief Scans the directory for Mod loading and mounting.
	 * @param Path Filesystem path supplied as path for the mod directory watch.
	 * @param Policy Policy supplied for the current operation.
	 * @param Previous Previous supplied for the current operation.
	 * @param Changes Changes supplied for the current operation.
	 * @param MountedSources Mounted sources supplied for the current operation.
	 * @param Canceled Canceled supplied for the current operation.
	 * @return Scan result for scan directory.
	 */
	static FScan ScanDirectory(const FString& Path, const FLoadPolicy& Policy, TConstArrayView<FObservation> Previous,
	                           const IO::FDirectoryChanges& Changes, const TMap<FString, FString>& MountedSources,
	                           const TAtomic<bool>& Canceled);
	/** @brief Attempts to register using the mod directory watch.
	 * @param Now Now supplied for the current operation.
	 */
	void TryRegister(double Now);

	/// Filesystem location for directory used by the mod directory watch.
	FString Directory;
	/// Records the policy selected for the mod directory watch.
	FLoadPolicy Policy;
	/// Records the watcher selected for the mod directory watch.
	IO::FDirectoryWatcher Watcher;
	/// Records the pending changes selected for the mod directory watch.
	IO::FDirectoryChanges PendingChanges;
	/// Collection of observations tracked by the mod directory watch.
	TArray<FObservation> Observations;
	/// Records the scan selected for the mod directory watch.
	TFuture<FScan> Scan;
	/// Shared cancellation state used by the mod directory watch.
	TSharedPtr<TAtomic<bool>, ESPMode::ThreadSafe> Cancellation;
	/// Records the next read at selected for the mod directory watch.
	double NextReadAt = 0.0;
	/// Records the next scan at selected for the mod directory watch.
	double NextScanAt = 0.0;
	/// Records the next registration at selected for the mod directory watch.
	double NextRegistrationAt = 0.0;
};
} // namespace Mod::Loader::Private
