// Copyright (c) 2026 Nelaric Contributors
/** @file ModPackageArchive.h
 * @brief Prepares and verifies the contents of Mod archives.
 * @details Part of the ModLoader module.
 */
#pragma once

#include "GenericPlatform/GenericPlatformFile.h"
#include "ModLoader.h"
#include "Templates/Atomic.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

namespace ModContent
{
struct FPortablePayload;
}

/// Private ModLoader admission and platform preparation contracts.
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

/// Class relationships derived from export indices before reading tags.
struct FGeneratedClassBinding
{
	/// Direct superclass, in this Mod or in the installed host.
	FString Parent;
	/// Native class that serializes the generated class object.
	FString Metaclass;
};

/// The required class and optional proof for an unregistered export.
struct FHostObjectImport
{
	/// Fully qualified object class expected by the portable linker.
	FString ClassPath;
	/// A worker resolved this exact import from the installed header.
	bool bVerifiedExport = false;
};

/// Host hard imports keyed by their path relative to one package.
struct FHostPackageImports
{
	/// Top-level assets, generated classes, defaults and nested objects.
	TMap<FString, FHostObjectImport> Objects;
};

/** @brief Carries admitted data and staging paths to the mount service.
 * @details For a portable Mod the preparation worker receives owned L0
 * and L1 snapshots and produces native containers before mounting.
 */
struct FPreparedPackage
{
	/// Validated Unreal plugin name used to install the mount point.
	FString PluginName;
	/// Backend of the release this archive target was validated against.
	EBackend Backend = EBackend::Pak;
	/// Owned input for deferred L2 generation. Empty for legacy archives.
	TSharedPtr<ModContent::FPortablePayload, ESPMode::ThreadSafe> PortableContent;
	/// True only after the portable worker validates the input and resolves L2.
	bool bPortable = false;
	/// Script object paths and their expected native class paths.
	TMap<FString, FString> ScriptObjects;
	/// Installed content referenced outside the portable Mod.
	TSet<FString> HostPackages;
	/// Typed hard imports only. Soft dependencies remain package names.
	TMap<FString, FHostPackageImports> HostObjectImports;
	/// Generated class paths and their graph-defined parent bindings.
	TMap<FString, FGeneratedClassBinding> GeneratedClasses;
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
	/** @brief Optional byte allowance shared across a serial load batch.
	 * @details The caller owns the counter and grants exclusive access to
	 * the reader. Only admitted, retained L0/L1 snapshots consume it.
	 */
	uint64* RemainingPortableBytes = nullptr;

	/** @brief Derives the shared portable input allowance for a batch.
	 * @return Byte limit accounting for available memory and section caps.
	 */
	static uint64 PortableByteLimit();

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
/** @brief Rechecks a deferred physical source against its admitted bytes.
 * @param Path Physical archive selected for mounting.
 * @param Expected SHA-256 captured by the archive reader.
 * @param Budget Shared worker cancellation flag and deadline.
 * @return True when the complete file still matches the selected archive.
 */
bool VerifyDeferredSource(const FString& Path, const FString& Expected, FPreparationBudget Budget);

/** @brief Verifies the archive before staging or queuing its assets.
 * @details Reads portable inputs into owned memory only after admission.
 * The supplied handle can be released when this function returns.
 * @param Policy Validated host policy applied to this archive.
 * @param Budget Limits verification and optional extraction.
 * @param Result Input path and destination for metadata or diagnostics.
 * @param OutPackage Receives verified paths, input bytes or a skip marker.
 * @param MountedIds IDs already resident or staged for this batch.
 * @param SuppliedArchive Optional read handle replacing the physical path.
 * @return True when the package was verified. Mounting is a separate step.
 */
bool PrepareArchive(const FLoadPolicy& Policy, FPreparationBudget Budget, FLoadResult& Result,
                    FPreparedPackage& OutPackage, const TSet<FString>* MountedIds = nullptr,
                    TUniquePtr<IFileHandle> SuppliedArchive = nullptr);
} // namespace Mod::Loader::Private
