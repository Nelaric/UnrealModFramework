// Copyright (c) 2026 Nelaric Contributors
/** @file ModPackageArchive.h
 * @brief Prepares and verifies the contents of Mod archives.
 * @details Part of the ModLoader module.
 */
#pragma once

#include "ModLoader.h"
#include "ModNativeTarget.h"
#include "Templates/Atomic.h"

namespace Mod::Loader
{
/** @brief Metadata for rechecking a staged desktop image immediately before
 * a native load.
 */
struct FNativeCode
{
	/// Physical path to the extracted desktop library.
	FString Path;
	/// Entry digest supplied by the v5 index. Empty for v6.
	FString Digest;
	/// Physical source used for byte comparison in the absence of a v6 digest.
	FString SourceArchive;
	/// Start of the native image in the source file, in bytes.
	uint64 Offset = 0;
	/// Admitted native image size in bytes, capped by the archive reader.
	uint64 Size = 0;
	/// Host architecture and image format from the validated target.
	Native::FTarget Target{Native::EArchitecture::X64, Native::EImageFormat::None};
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
/** @brief Rechecks the staged image before opening a desktop library.
 * @param Package Package prepared by the loader.
 * @validation Checks the legacy entry digest or compares the staged image
 * to the v6 source range.
 * @failure Returns false for changed or unavailable files and on
 * content-only hosts.
 * @return True if the selected image still matches its archive.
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
/** @brief Reads a physical .mod and prepares the host target for mounting.
 * @pre Supply a validated policy, a fresh Result with Path set and an empty
 * OutPackage.
 * @param MountedIds Optional snapshot of identities whose extraction should
 * be skipped.
 * @validation Shares wire and host checks with InspectArchive. Only v5 uses
 * digest admission.
 * @post On success, OutPackage contains resolved cache paths or is marked
 * skipped.
 * @failure Returns false with Result.Error and Result.Detail set. No
 * containers are mounted.
 * @param Budget Time limit and cancellation state.
 * @param OutPackage Receives cache paths for the selected target.
 * @param Policy Host package selection and admission settings.
 * @param Result Operation outcome or completed scan.
 * @return True if the archive can proceed to admission.
 */
bool PrepareArchive(const FLoadPolicy& Policy, FPreparationBudget Budget, FLoadResult& Result,
                    FPreparedPackage& OutPackage, const TSet<FString>* MountedIds = nullptr);
} // namespace Mod::Loader::Private
