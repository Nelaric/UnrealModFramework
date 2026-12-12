// Copyright (c) 2026 Nelaric Contributors
/** @file InstallationStorage.h
 * @brief Defines the physical transaction boundary shared by import,
 * removal and discovery.
 */
#pragma once

#include "GenericPlatform/GenericPlatformFile.h"
#include "Misc/DateTime.h"
#include "ModInstallation.h"
#include "Templates/Atomic.h"
#include "Templates/SharedPointer.h"

/** @brief Internal installation operations. Only the game thread publishes
 * or retires versions.
 */
namespace Mod::Management::Private
{
/** @brief The worker writes byte counts. The game thread requests
 * cancellation and samples progress.
 */
struct FImportProgress
{
	/// Set once, observed between copy blocks and again before committing.
	TAtomic<bool> bCancelled{false};
	/// Number of bytes the file source has written.
	TAtomic<int64> Copied{0};
	/// Source length in bytes, or -1 for a stream with no declared length.
	TAtomic<int64> Total{-1};
};

/** @brief Game-thread callbacks and source information for a single local or
 * provider transfer.
 */
struct FInstallRequest
{
	/// Read-only source path or platform reference.
	FString Source;
	/** @brief None for a local import. Downloads require a provider and an item
	 * reference.
	 */
	FName Provider;
	/// Opaque provider item reference. Never interpreted as a path.
	FString ItemId;
	/** @brief Shared progress remains valid until the worker and its game-thread
	 * owner both finish.
	 */
	TSharedRef<FImportProgress, ESPMode::ThreadSafe> Progress = MakeShared<FImportProgress, ESPMode::ThreadSafe>();
	/// Optional game-thread progress notification in bytes.
	TFunction<void(int64, int64)> Report;
	/** @brief Required terminal callback receiving success, the installed
	 * package or an empty record, and a diagnostic.
	 */
	TFunction<void(bool, FModInstallation, FString)> Done;
};

/** @brief Submits a local import on the game thread.
 * @pre Request has no provider and includes a completion callback.
 * @validation Enforces local import policy independently of platform
 * downloads.
 * @failure Policy rejection and shutdown complete the request
 * synchronously.
 * @param Request Parameters for the current operation.
 */
void StartLocalImport(FInstallRequest Request);

/** @brief An unpublished worker result. Its owner must commit or discard its
 * private directory exactly once.
 */
struct FPreparedInstallation
{
	/// Unique directory under the transaction root, empty if allocation failed.
	FString Workspace;
	/// Inspected package with the intended final path, valid on success.
	FModInstallation Package;
	/** @brief Last-write time of the private copy before archive inspection,
	 * checked again at publication.
	 */
	FDateTime Modified;
	/// A nonempty diagnostic prevents publication.
	FString Error;
};

/// Rejection data passed from physical inspection to the inventory scan.
struct FInspectionFailure
{
	/// Category and explanation, without a storage path or source receipt.
	FString Detail;
	/// Host incompatibility can be reported at the initial startup gate.
	bool bIncompatible = false;
};

/** @brief Physical package storage. Paths are fixed on the game thread
 * before worker access.
 * @details Only framework-owned version directories and transaction files
 * are eligible for removal.
 */
class FInstallationStorage final
{
public:
	/** @brief Resolves persistent storage and the legacy Mods path without
	 * creating either directory.
	 */
	FInstallationStorage();

	/** @brief Reclaims abandoned staging and retirement directories before the
	 * first transfer.
	 * @validation Limits deletion to known filenames in direct,
	 * transaction-named child directories.
	 */
	void Recover() const;

	/** @brief Prepares the placement directory for the native watch.
	 * @return True if a physical, non-symlink directory is available.
	 */
	bool PreparePlacementDirectory() const;

	/** @brief Appends physical archive paths from the requested part of the
	 * inventory.
	 * @validation Checks each directory boundary and skips links and unexpected
	 * layouts.
	 * @return False on an incomplete enumeration. A missing root is an empty
	 * inventory.
	 * @param OutPaths Receives the discovered file paths.
	 * @param bManaged True for framework-owned installations.
	 */
	bool Enumerate(bool bManaged, TArray<FString>& OutPaths) const;

	/** @brief Samples a managed receipt without following file links.
	 * @param Path Physical path to the managed archive.
	 * @return Receipt metadata, invalid for a missing or unsafe receipt.
	 */
	static FFileStatData ReceiptStamp(const FString& Path);

	/** @brief Inspects one discovered package and restores managed provenance.
	 * @validation Delegates the archive format to the loader and matches
	 * managed records to their canonical path.
	 * @return True if OutPackage is usable in the inventory.
	 * @param OutPackage Receives the installation only on success.
	 * @param Failure Receives the rejection category and detail on failure.
	 * @param Path Filesystem path of the requested file or directory.
	 * @param bManaged True for framework-owned installations.
	 */
	bool ReadPackage(const FString& Path, bool bManaged, FModInstallation& OutPackage,
	                 FInspectionFailure& Failure) const;

	/** @brief Copies, inspects and records a source in a fresh workspace on a
	 * worker thread.
	 * @pre Keep Request alive and immutable until return. Only its atomic
	 * progress fields are shared.
	 * @return An unpublished result, including the workspace to reclaim on
	 * failure.
	 * @param Request Parameters for the current operation.
	 */
	FPreparedInstallation Prepare(const FInstallRequest& Request) const;

	/** @brief Makes a prepared package and its source record visible in one
	 * same-volume rename.
	 * @pre Call on the game thread after checking cancellation, policy and
	 * duplicate versions.
	 * @failure Sets Prepared.Error and leaves ownership of the workspace with
	 * the caller.
	 * @return True if the installation was published.
	 * @param Prepared Private workspace and inspected package.
	 */
	bool Commit(FPreparedInstallation& Prepared) const;

	/** @brief Reclaims the private files of an unsuccessful or cancelled
	 * transfer.
	 * @pre Prepared belongs to this store. Cleanup failures remain recoverable
	 * at startup.
	 * @param Prepared Private workspace and inspected package.
	 */
	void Discard(const FPreparedInstallation& Prepared) const;

	/** @brief Retires an exact managed version through a private directory
	 * rename.
	 * @pre The game thread has cleared any mount for this version.
	 * @validation Rechecks ownership and rejects links and unexpected directory
	 * contents.
	 * @failure Returns false with Error and leaves the version installed.
	 * @param Error Diagnostic populated when the operation fails.
	 * @param Package Package whose metadata or lifetime is being examined.
	 * @return True if the installation left the managed store.
	 */
	bool Retire(const FModInstallation& Package, FString& Error) const;

	/** @brief Absolute directory for manually placed packages. The framework
	 * never owns these files.
	 */
	const FString PlacementDirectory;

private:
	/// The persistent, per-game ModStorage root.
	const FString Root;
	/// Canonical GUID and version directories containing committed packages.
	const FString Installed;
	/** @brief Private staging and retirement directories on the same filesystem
	 * as Installed.
	 */
	const FString Transactions;
};
} // namespace Mod::Management::Private
