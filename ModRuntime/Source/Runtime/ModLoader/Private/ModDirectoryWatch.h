// Copyright (c) 2026 Nelaric Contributors
#pragma once

#include "Async/Future.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "ModDirectoryWatcher.h"
#include "ModPackageArchive.h"

namespace Mod::Loader::Private
{
struct FWatchedPackage
{
	FLoadResult Result;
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
	/// Reconfigures the watched directory and cancels the previous scan.
	void Start(FString InDirectory, const FLoadPolicy& InPolicy);
	/// Seeds observations so unchanged startup archives skip preparation.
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
	const FString& GetDirectory() const
	{
		return Directory;
	}

private:
	struct FObservation
	{
		FString Path;
		FFileStatData Stat;
		int32 AttemptsLeft;
	};

	struct FScan
	{
		TArray<FObservation> Observations;
		FWatchedChanges Changes;
		bool bNeedsAnotherScan = false;
	};

	static FScan ScanDirectory(const FString& Path, const FLoadPolicy& Policy, TConstArrayView<FObservation> Previous,
	                           const IO::FDirectoryChanges& Changes, const TMap<FString, FString>& MountedSources,
	                           const TAtomic<bool>& Canceled);
	void TryRegister(double Now);

	FString Directory;
	FLoadPolicy Policy;
	IO::FDirectoryWatcher Watcher;
	IO::FDirectoryChanges PendingChanges;
	TArray<FObservation> Observations;
	TFuture<FScan> Scan;
	TSharedPtr<TAtomic<bool>, ESPMode::ThreadSafe> Cancellation;
	double NextReadAt = 0.0;
	double NextScanAt = 0.0;
	double NextRegistrationAt = 0.0;
};
} // namespace Mod::Loader::Private
