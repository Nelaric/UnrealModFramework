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
/// Identifies the staged native image to reverify before library load.
struct FNativeCode
{
	/// Path to the extracted native image in the package cache.
	FString Path;
	/// SHA-256 of the image declared by the selected archive target.
	FString Digest;
};
} // namespace Mod::Loader

namespace Mod::Loader::Private
{
/// Container backend selected by the installed game release.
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

/// Paths to a selected container and any paired IoStore table.
struct FNativeContainer
{
	/// Pak file to inspect and mount from the selected archive target.
	FString PakPath;
	/// IoStore .utoc path for a paired container, empty for Pak only.
	FString TocPath;
};

/// Carries staging paths consumed by mounting after admission.
struct FPreparedPackage
{
	/// Validated Unreal plugin name used to install the mount point.
	FString PluginName;
	/// Backend of the release this archive target was validated against.
	EBackend Backend = EBackend::Pak;
	/// Cache root of the selected platform's staged content.
	FString StageRoot;
	/// Relative Unreal content prefix checked when inspecting containers.
	FString ContentRelativePath;
	/// Verified container paths for the selected target, in index order.
	TArray<FNativeContainer> Containers;
	/// Digest verified for a known Mod ID, with staging intentionally skipped.
	bool bSkipped = false;
};

/// Carries one archive from preparation through admission and mounting.
struct FPackageLoad
{
	/// Accumulates archive metadata, mount outcome and diagnostics.
	FLoadResult Result;
	/// Holds the verified staging paths consumed only after admission.
	FPreparedPackage Prepared;
};

/** @brief Tests the host's enabled set and optional archive pin.
 * @param Package Candidate with the archive identity resolved.
 * @param Selection Host selection. An unset enabled set admits any ID.
 * @return True if both the enabled set and any digest pin admit it.
 */
bool IsArchiveSelected(const FMountedPackage& Package, const FPackageSelection& Selection);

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

/** @brief Records a failure while preserving package and source identity.
 * @param Result Outcome whose error and diagnostic are replaced.
 * @param Error Public load error to report.
 * @param Detail Diagnostic explaining this failure.
 * @return False for direct propagation by a boolean load stage.
 */
bool Fail(FLoadResult& Result, ELoadError Error, FString Detail);
/** @brief Rehashes the cached native image before it can be loaded.
 * @param Package Mounted package declaring the expected path and digest.
 * @return True only for a readable, bounded, non-link image with that hash.
 */
bool VerifyNativeExtension(const FMountedPackage& Package);
/** @brief Checks host policy bounds and archive identity syntax.
 * @param Policy Requested preparation timeout, selection and trust data.
 * @param Result Receives InvalidPolicy and the first diagnostic on failure.
 * @return True when preparation can use the policy.
 */
bool ValidatePolicy(const FLoadPolicy& Policy, FLoadResult& Result);
/** @brief Checks the path syntax accepted by archive entries.
 * @param Path Slash-delimited path relative to the staging root.
 * @return True when syntax and byte, character and component bounds hold.
 */
bool IsSafeRelativePath(FStringView Path);
/** @brief Scans the immediate physical Mod directory.
 * @param Budget Limits traversal by cancellation and platform time.
 * @param Paths Receives archive paths sorted on success.
 * @param Result Supplies the directory in Path and receives any failure.
 * @return True if the bounded scan completed. Discard partial paths on
 * failure.
 */
bool FindArchives(FPreparationBudget Budget, TArray<FString>& Paths, FLoadResult& Result);
/** @brief Verifies the archive and stages the matching target.
 * @param Policy Validated host policy applied to this archive.
 * @param Budget Limits verification and optional extraction.
 * @param Result Supplies the archive in Path and receives metadata or error.
 * @param OutPackage Receives verified paths, or a skipped marker.
 * @param MountedIds Optional IDs whose archive needs verification only.
 * @return True when the package was verified. Mounting is a separate step.
 */
bool PrepareArchive(const FLoadPolicy& Policy, FPreparationBudget Budget, FLoadResult& Result,
                    FPreparedPackage& OutPackage, const TSet<FString>* MountedIds = nullptr);
} // namespace Mod::Loader::Private
