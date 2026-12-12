// Copyright (c) 2026 Nelaric Contributors
/** @file ModArchiveReader.h
 * @brief Internal contracts between the UMFMOD wire reader, host release resolver and cache.
 */
#pragma once

#include "ModPackageArchive.h"

class FJsonObject;

/// Shared, read-only archive decoding. Each operation owns its file handle and mutable state.
namespace Mod::Loader::Private::Archive
{
/// Last wire revision with digest-based archive and payload admission.
inline constexpr uint8 LegacyVersion = 5;
/// GUID-based packages use ordered subsets of the target table.
inline constexpr uint8 GuidVersion = 6;
/// Upper bound across all target groups, including non-host targets.
inline constexpr int32 MaxEntries = 65536;
/// Maximum individual desktop image size in bytes.
inline constexpr uint64 MaxNativeExtensionBytes = 64ull * 1024 * 1024;

/// A wire target is uniquely identified by all three platform strings.
struct FTargetSpec
{
	/// Unreal build target platform.
	const TCHAR* Platform;
	/// CPU architecture as written to the release record.
	const TCHAR* Architecture;
	/// Cooked content variant, including the Android texture format.
	const TCHAR* CookPlatform;
	/// Permitted desktop library format, or None for content-only targets.
	Native::EImageFormat Image;

	/** @brief Returns the binary target corresponding to this fixed table entry.
	 * @assumes The table contains only x64 and arm64 architectures.
	 */
	Native::FTarget NativeTarget() const
	{
		return {FCString::Strcmp(Architecture, TEXT("x64")) == 0 ? Native::EArchitecture::X64
		                                                         : Native::EArchitecture::Arm64,
		        Image};
	}
};

/// Wire order shared with the publisher. The desktop prefix is the entire v5 table.
inline constexpr FTargetSpec Targets[] = {
#define MOD_TARGET(Platform, Arch, Cook, Format)                                                                       \
	{TEXT(#Platform), TEXT(#Arch), TEXT(#Cook), Native::EImageFormat::Format},
#include "ModPackageTargets.inl"
#undef MOD_TARGET
};

/// Host release selected independently of the candidate archive.
struct FHostRelease
{
	/// Index in Targets, valid only after ReadHostRelease succeeds.
	int32 TargetIndex = INDEX_NONE;
	/// Installed release or the equivalent record derived from the running game.
	TSharedPtr<FJsonObject> Release;
};

/// Original metadata kept until legacy digest calculation finishes on the same file handle.
struct FArchiveBytes
{
	/// Exact 64-byte header, including the wire revision.
	TArray<uint8> Header;
	/// UTF-8 manifest immediately following the header.
	TArray<uint8> Manifest;
	/// UTF-8 index occupying the end of the file.
	TArray<uint8> Index;
	/// Absolute byte offset of the index, also the exclusive end of the payload.
	uint64 IndexOffset = 0;
};

/// A validated, contiguous slice of the archive's payload region.
struct FEntry
{
	/// Safe relative path in this target's extraction directory.
	FString Path;
	/// v5 entry SHA-256, empty for v6.
	FString Digest;
	/// Starting byte relative to the beginning of the archive.
	uint64 Offset = 0;
	/// Nonzero payload byte count.
	uint64 Size = 0;
};

/// Per-target information kept only for the matching host after the index is validated.
struct FArchiveContents
{
	/// Mount plan with relative container paths until extraction succeeds.
	FPreparedPackage Prepared;
	/// Position in the ordered Targets table.
	int32 TargetIndex = INDEX_NONE;
	/// Independent project cooks can supply a native image without cooked containers.
	bool bIndependentCook = false;
	/// Index in Entries of the sole native payload, or INDEX_NONE for content-only packages.
	int32 NativeIndex = INDEX_NONE;
	/// Files in on-disk order, each with an independently bounded range.
	TArray<FEntry> Entries;
};

/** @brief Checks the ASCII identifier syntax shared by host releases and load policy.
 * @return Whether Value is a nonempty identifier of at most 128 characters.
 */
bool IsIdentifier(FStringView Value);
/** @brief Validates the 64 hexadecimal digits used in legacy SHA-256 fields.
 * @return Whether Value has the required length and alphabet.
 */
bool IsDigest(FStringView Value);
/** @brief Decodes a bounded UTF-8 JSON object with unique keys.
 * @failure Returns false on invalid encoding, excessive nesting or malformed JSON.
 */
bool ReadObject(TConstArrayView<uint8> Bytes, TSharedPtr<FJsonObject>& OutObject);
/** @brief Validates a JSON text object embedded in a profile or supplied as decoded UTF-8.
 * @failure Returns false before accepting ambiguous or oversized JSON structures.
 */
bool ReadJsonText(const FString& Text, TSharedPtr<FJsonObject>& OutObject);
/** @brief Checks the release or manifest format and numeric schema revision.
 * @return True only when both fields match exactly.
 */
bool IsSchema(const FJsonObject& Object, const TCHAR* Format, uint8 ExpectedVersion);
/** @brief Resolves the host's platform, architecture, cook flavor and release settings.
 * @failure Returns false with Error set if the target or installed release cannot be used.
 */
bool ReadHostRelease(FHostRelease& Host, FString& Error);
/** @brief Reads one target profile and validates its release against the wire table and host.
 * @pre Result.Package contains the parsed manifest and Host was resolved by ReadHostRelease.
 * @post The target index and backend are available on success.
 * @failure Returns false with the rejection in Result.
 */
bool ReadProfile(const FJsonObject& Group, const FHostRelease& Host, FArchiveContents& Contents, FLoadResult& Result);
/** @brief Parses the complete metadata and validates all target ranges without extracting any files.
 * @pre Input is an open physical archive. All output records are fresh.
 * @validation Checks the layout, identity, declaration schemas, release, paths, pairs and native images.
 * @post On success Selected contains the matching payload, and Bytes retains the original metadata.
 * @failure Returns false with Result.Error and Result.Detail set.
 */
bool ReadArchive(IFileHandle& Input, FPreparationBudget Budget, FLoadResult& Result, FArchiveContents& Selected,
                 FArchiveBytes& Bytes);
} // namespace Mod::Loader::Private::Archive
