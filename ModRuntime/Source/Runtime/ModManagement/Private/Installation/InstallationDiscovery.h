// Copyright (c) 2026 Nelaric Contributors
/** @file InstallationDiscovery.h
 * @brief Tracks physical packages independently of process mounts, worlds
 * and profiles.
 */
#pragma once

#include "Async/Future.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "InstallationStorage.h"
#include "ModDirectoryWatcher.h"

/// Private directory reconciliation and change delivery.
namespace Mod::Management::Private
{
/** @brief Changes published together after a complete scan. Removed packages
 * may still be mounted.
 */
struct FInventoryChanges
{
	/// Prior versions whose original file disappeared or was replaced.
	TArray<FModInstallation> Removed;
	/// Whether any visible package was added, replaced or removed.
	bool bChanged = false;
};

/** @brief Game-thread inventory with a single background scan and a
 * game-thread HAL watch.
 * @details The first snapshot is synchronous for startup selection. Later
 * scans reuse stable metadata.
 */
class FInstallationDiscovery final
{
public:
	/** @brief Shares immutable storage paths with the installation service.
	 * @pre InStorage outlives Shutdown and all scans.
	 * @param InStorage Physical store containing the managed versions.
	 */
	explicit FInstallationDiscovery(const FInstallationStorage& InStorage);

	/** @brief Refreshes inventory for a startup gate, including subsequent PIE
	 * sessions.
	 * @param bEnablePlacement Whether to include archives in the legacy Mods
	 * directory.
	 * @failure A failed enumeration retains the previous complete snapshot and
	 * schedules a retry.
	 * @return Changes since the previous inventory.
	 */
	FInventoryChanges Refresh(bool bEnablePlacement);

	/** @brief Coalesces native events, polls on mobile and applies completed
	 * worker snapshots.
	 * @return Visible changes, if any. Incomplete scans cannot remove existing
	 * installations.
	 */
	FInventoryChanges Tick();

	/** @brief Requests an early scan after a mobile application resumes. Safe to
	 * signal from another thread.
	 */
	void RequestRescan();

	/** @brief Stops native notifications and waits for outstanding file reads on
	 * module shutdown.
	 */
	void Shutdown();

	/** @brief Copies visible packages in deterministic path order, omitting
	 * invalid and unfinished new archives.
	 * @return Copy of the currently installed packages.
	 */
	TArray<FModInstallation> Snapshot() const;

	/** @brief Records a just-committed package before its completion callback.
	 * @pre No other installation owns this physical path.
	 * @param Package Package whose metadata or lifetime is being examined.
	 */
	void Add(const FModInstallation& Package);

	/** @brief Removes a committed retirement from the inventory before the next
	 * notification.
	 * @pre Path names the retired managed file.
	 * @param Path Filesystem path of the requested file or directory.
	 */
	void Forget(const FString& Path);

	/** @brief Checks whether a managed file still matches its last successful
	 * inspection.
	 * @return False while a replacement is settling or after an external file
	 * change.
	 * @param Path Filesystem path of the requested file or directory.
	 */
	bool IsCurrent(const FString& Path) const;

private:
	/** @brief An observation can precede a successful inspection by several
	 * polling intervals.
	 */
	struct FObservation
	{
		/// Always present, even for a temporarily unreadable package.
		FString Path;
		/// Size and timestamps sampled before inspection.
		FFileStatData Stamp;
		/// Managed receipt observed alongside the archive, invalid if absent.
		FFileStatData Receipt;
		/// Bounded diagnostic retained until the file changes or succeeds.
		FString Rejection;
		/// Distinguishes managed provenance checks from local placement.
		bool bManaged = false;
		/// Last stable package, empty for a new or invalid file.
		FModInstallation Package;
		/// Remaining inspections for a file that has not settled. Zero means settled.
		int32 Attempts = 0;
	};

	/** @brief Complete replacement snapshot or an incomplete attempt that cannot
	 * be applied.
	 */
	struct FScan
	{
		/// Observations in physical path order.
		TArray<FObservation> Files;
		/// False on enumeration failure or interrupted work.
		bool bComplete = false;
		/// True while at least one package needs another stable observation.
		bool bRetry = false;
	};

	/** @brief Finds a path in a sorted snapshot without folding case on
	 * case-sensitive filesystems.
	 * @param Observations File records from the most recent scan.
	 * @param Path Filesystem path of the requested file or directory.
	 * @return Matching observation or null if the path is new.
	 */
	static const FObservation* Find(const TArray<FObservation>& Observations, const FString& Path);

	/** @brief Enumerates current paths and inspects only new or changed files.
	 * @pre Previous and Changes are immutable snapshots owned by the calling
	 * thread.
	 * @return Stable and pending observations for both installation sources.
	 * @param Changes Notifications since the last directory snapshot.
	 * @param Previous Previous stable observations.
	 * @param bStartup Whether this is the initial inventory scan.
	 */
	FScan Scan(const TArray<FObservation>& Previous, const IO::FDirectoryChanges& Changes, bool bStartup) const;

	/** @brief Applies one complete worker result and computes the net changes.
	 * @failure Retries partial scans without replacing the live table.
	 * @param Result Operation outcome or completed scan.
	 * @return Inventory changes resulting from the completed scan.
	 */
	FInventoryChanges Apply(FScan Result);

	/** @brief Polls the native watch and periodically retries registrations that
	 * became unavailable.
	 * @param Now Monotonic time in seconds.
	 */
	void Poll(double Now);

	/** @brief Prevents an older worker snapshot from overwriting a committed
	 * installation or retirement.
	 */
	void InvalidateScan();

	/// Immutable per-process directory layout owned by the module.
	const FInstallationStorage& Storage;
	/** @brief Authoritative, game-thread-only observations of both managed and
	 * manual archives.
	 */
	TArray<FObservation> Files;
	/// Native desktop watcher, inactive on platforms with no HAL registration.
	IO::FDirectoryWatcher Watcher;
	/// Events accumulated since the last scan began.
	IO::FDirectoryChanges Pending;
	/// Sole worker result. The worker owns a copy of the previous observations.
	TFuture<FScan> InFlight;
	/** @brief True if the game thread changed the inventory after the worker
	 * snapshot was taken.
	 */
	bool bInvalidated = false;
	/// Placement setting fixed for the lifetime of each worker scan.
	bool bPlacement = false;
	/// Termination request checked between archive reads.
	TAtomic<bool> bStopping{false};
	/// Foreground notification consumed by the next game-thread poll.
	TAtomic<bool> bRescanRequested{false};
	/// Monotonic time of the next directory enumeration, in seconds.
	double NextScan = 0;
	/// Monotonic time of the next notification poll.
	double NextPoll = 0;
	/// Monotonic time of the next HAL watch registration attempt.
	double NextRegistration = 0;
};
} // namespace Mod::Management::Private
