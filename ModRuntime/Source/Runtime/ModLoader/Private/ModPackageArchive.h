// Copyright (c) 2026 Nelaric Contributors
/** @file ModPackageArchive.h
 * @brief Prepares and verifies the contents of Mod archives.
 * @details Part of the ModLoader module.
 */
#pragma once

#include "ModLoader.h"
#include "Templates/Atomic.h"

namespace Mod::Loader
{
/// Provides native code support for Mod loading and mounting.
struct FNativeCode
{
	/// Filesystem location for path used by the native code.
	FString Path;
	/// Digest of the digest input.
	FString Digest;
};
} // namespace Mod::Loader

namespace Mod::Loader::Private
{
/// Values used to distinguish backend in Mod loading and mounting.
enum class EBackend : uint8
{
	/// Mounts assets from an Unreal Pak archive.
	Pak,
	/// Mounts assets from an Unreal IoStore container.
	IoStore,
};

/** @brief Handles installed mod directory for Mod loading and mounting.
 * @return Text result for installed mod directory.
 */
FString InstalledModDirectory();
/** @brief Reads the host backend used by Mod loading and mounting.
 * @param OutBackend Destination for the backend.
 * @param Error Receives diagnostic information if the operation fails.
 * @return True on success, or false when the operation cannot complete.
 */
bool ReadHostBackend(EBackend& OutBackend, FString& Error);

/// Provides native container support for Mod loading and mounting.
struct FNativeContainer
{
	/// Filesystem location for pak used by the native container.
	FString PakPath;
	/// Filesystem location for toc used by the native container.
	FString TocPath;
};

/// Carries the prepared package used by Mod loading and mounting.
struct FPreparedPackage
{
	/// Records the plugin name selected for the prepared package.
	FString PluginName;
	/// Records the backend selected for the prepared package.
	EBackend Backend = EBackend::Pak;
	/// Filesystem location for stage used by the prepared package.
	FString StageRoot;
	/// Filesystem location for content relative used by the prepared package.
	FString ContentRelativePath;
	/// Collection of containers tracked by the prepared package.
	TArray<FNativeContainer> Containers;
	/// Flag consulted when handling skipped in the prepared package.
	bool bSkipped = false;
};

/// Shared preparation limit used while scanning and verifying archives.
struct FPreparationBudget
{
	/// Absolute deadline in the FPlatformTime::Seconds clock domain.
	double Deadline;
	/// Optional cancellation flag borrowed for the preparation operation.
	const TAtomic<bool>* Cancellation = nullptr;

	/** @brief Whether cancellation was requested or the deadline was reached.
	 * @return True when the expired condition holds.
	 */
	bool IsExpired() const;
};

/** @brief Returns the fail associated with Mod loading and mounting.
 * @param Result Result record associated with the operation.
 * @param Error Error supplied for the current operation.
 * @param Detail Detail supplied for the current operation.
 * @return Whether Mod loading and mounting accepted the requested operation.
 */
bool Fail(FLoadResult& Result, ELoadError Error, FString Detail);
/** @brief Verifies the native extension for Mod loading and mounting.
 * @param Package Package supplied for the current operation.
 * @return Whether Mod loading and mounting accepted the requested operation.
 */
bool VerifyNativeExtension(const FMountedPackage& Package);
/** @brief Validates the policy for Mod loading and mounting.
 * @param Policy Policy supplied for the current operation.
 * @param Result Result record associated with the operation.
 * @return Whether Mod loading and mounting accepted the requested operation.
 */
bool ValidatePolicy(const FLoadPolicy& Policy, FLoadResult& Result);
/** @brief Reports whether the current value is safe relative path.
 * @param Path Filesystem path supplied as path for Mod loading and mounting.
 * @return True when the safe relative path condition holds.
 */
bool IsSafeRelativePath(FStringView Path);
/** @brief Looks up the archives used by Mod loading and mounting.
 * @param Budget Budget supplied for the current operation.
 * @param Paths Paths supplied for the current operation.
 * @param Result Result record associated with the operation.
 * @return True on success, or false when the operation cannot complete.
 */
bool FindArchives(FPreparationBudget Budget, TArray<FString>& Paths, FLoadResult& Result);
/** @brief Prepares the archive used by Mod loading and mounting.
 * @param Policy Policy supplied for the current operation.
 * @param Budget Budget supplied for the current operation.
 * @param Result Result record associated with the operation.
 * @param OutPackage Destination for the package.
 * @param MountedIds Mounted IDs supplied for the current operation.
 * @return True on success, or false when the operation cannot complete.
 */
bool PrepareArchive(const FLoadPolicy& Policy, FPreparationBudget Budget, FLoadResult& Result,
                    FPreparedPackage& OutPackage, const TSet<FString>* MountedIds = nullptr);
} // namespace Mod::Loader::Private
