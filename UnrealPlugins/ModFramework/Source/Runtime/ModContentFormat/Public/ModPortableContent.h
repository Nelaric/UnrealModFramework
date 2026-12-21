// Copyright (c) 2026 Nelaric Contributors
/** @file ModPortableContent.h
 * @brief Versioned source and relocatable package records shared by the
 * author editor and runtime.
 * @details Strings and package references are independent of process-local
 * pointers and name indices.
 */
#pragma once

#include "CoreMinimal.h"
#include "IO/IoHash.h"

/// Content produced by an author SDK and specialized by an admitted host.
namespace ModContent
{
/// Maximum size in bytes of each bounded source or portable stream.
inline constexpr int32 MaxSectionSize = 1024 * 1024 * 1024;
/// Maximum number of migrated source files including detached payloads.
inline constexpr int32 MaxSourceFiles = 65536;
/// Maximum constant instances between a shader owner and its base material.
inline constexpr int32 MaxMaterialInstances = 128;
/// Wire revision shared by the source and portable sections.
inline constexpr uint32 ContentVersion = 1;

/** @brief Verified section bytes. Both sections participate in archive
 * identity, derived files never do.
 */
struct FPortablePayload
{
	/// Complete uncooked packages and their backed payloads.
	TArray<uint8> Source;
	/// Rebuildable portable object and resource graphs.
	TArray<uint8> Portable;
	/// SHA-256 identity of the compatible host contract.
	FString ContractDigest;
};

/// One physical uncooked file relative to the migrated plugin Content root.
struct FSourceFile
{
	/// Case-preserved, slash-delimited path.
	FString Path;
	/// Original payload, including any package trailer.
	TArray<uint8> Data;
};

/// A custom serialization version needed by an export.
struct FPortableVersion
{
	/// Custom version namespace.
	FGuid Key;
	/// Exact protocol version.
	int32 Version = 0;
};

/** @brief Object references use zero for null, a one-based positive export or
 * a negated one-based import.
 */
struct FPortableImport
{
	/// Package defining the class of the imported object.
	FString ClassPackage;
	/// Imported object's class name.
	FString ClassName;
	/// Name within its outer.
	FString ObjectName;
	/// Import owning this object, zero for a package.
	int32 Outer = 0;
};

/** @brief Link-time fixup kinds. Each record replaces a zeroed region of the
 * export stream.
 */
enum class ERelocation : uint8
{
	/// Two little-endian words naming a plain name and its internal number.
	Name,
	/// A signed import/export reference.
	Object,
	/// Inline the built resource at the indicated stream position.
	Resource
};

/// A name, object or resource encoded without a platform-local address.
struct FRelocation
{
	/// Byte position in the original export stream.
	int32 Offset = 0;
	/// Wire encoding selected at link time.
	ERelocation Kind = ERelocation::Object;
	/// Name index, signed object reference or package-local slot index.
	int32 Index = 0;
	/// Internal FName number, zero for object and resource references.
	int32 Number = 0;
};

/** @brief A platform-dependent span of serialized data, built from a
 * semantic description.
 */
struct FResourceSlot
{
	/// Stable builder identifier.
	FString Kind;
	/// Canonical resource input bytes.
	TArray<uint8> Input;
	/// Indices of other resource slots needed before building this one.
	TArray<int32> Dependencies;
};

/// A portable asset registry tag visible to the runtime.
struct FPortableAssetTag
{
	/// Unique tag name within this export.
	FString Name;
	/// Registry text after namespace migration.
	FString Value;
};

/// Object description plus property, custom and program streams.
struct FPortableExport
{
	/// Object name including any numbered suffix.
	FString ObjectName;
	/// Signed class reference.
	int32 Class = 0;
	/// Signed outer reference, zero for a top-level export.
	int32 Outer = 0;
	/// Signed superclass reference, zero if absent.
	int32 Super = 0;
	/// Signed archetype or CDO reference used to initialize this object.
	int32 Template = 0;
	/// Stable subset of loadable object flags.
	uint32 ObjectFlags = 0;
	/// Whether this export is represented in the asset registry.
	bool bIsAsset = false;
	/// Start of script properties relative to this export.
	int32 ScriptStart = 0;
	/// End of script properties relative to this export.
	int32 ScriptEnd = 0;
	/** @brief Ordered EDL groups, serialize-before-serialize,
	 * create-before-serialize, serialize-before-create and create-before-create.
	 */
	TArray<int32> Dependencies[4];
	/** @brief Tagged object data with zeroed name and object fixups and one byte
	 * per slot marker.
	 */
	TArray<uint8> Data;
	/// Ordered, non-overlapping fixups in Data.
	TArray<FRelocation> Relocations;
	/// Searchable runtime metadata sorted by tag name.
	TArray<FPortableAssetTag> AssetTags;
};

/// Platform-neutral, individually linkable package.
struct FPortablePackage
{
	/// Absolute virtual package under the Mod's GUID mount point.
	FString PackageName;
	/// Runtime package flags, including the map bit.
	uint32 PackageFlags = 0;
	/// Serialized names without process indices.
	TArray<FString> Names;
	/// Non-local object symbols in reference order.
	TArray<FPortableImport> Imports;
	/// Objects to be created by the native loader.
	TArray<FPortableExport> Exports;
	/// Required protocol revisions.
	TArray<FPortableVersion> CustomVersions;
	/// Soft package dependencies.
	TArray<FString> SoftReferences;
	/// Platform data to specialize before linking.
	TArray<FResourceSlot> Resources;
	/** @brief Relative L0 external actor and object files owned by this map or
	 * streaming cell, in case-sensitive order.
	 */
	TArray<FString> SourcePackages;
};

/// Shared identity and all packages in canonical order.
struct FPortableContent
{
	/// GUID-derived plugin name without slashes.
	FString PluginName;
	/// Cross-platform contract identity.
	FString ContractDigest;
	/// SHA-256 digest of the exact source section.
	FString SourceDigest;
	/// Engine changelist whose binary protocols were used by the compiler.
	uint32 Changelist = 0;
	/// Canonically ordered migrated packages.
	TArray<FPortablePackage> Packages;
};

/** @brief Checks a portable relative file path before concatenating with a
 * trusted root.
 * @param RelativePath Path from the source inventory or a container file.
 * @return True for a bounded canonical path without traversal, device or
 * alias components.
 */
MODCONTENTFORMAT_API bool IsSafePath(const FString& RelativePath);

/** @brief Computes lowercase SHA-256 for content identity.
 * @param Bytes Complete immutable input.
 * @return Hexadecimal digest.
 */
MODCONTENTFORMAT_API FString Digest(TConstArrayView<uint8> Bytes);

/** @brief Hashes one package using the same canonical field encoding as the
 * portable graph.
 * @param Package One unmodified portable graph member, before resource
 * specialization.
 * @pre The portable graph is already validated.
 * @return Lowercase SHA-256, or an empty string if encoding or hashing
 * failed.
 */
MODCONTENTFORMAT_API FString PortablePackageDigest(const FPortablePackage& Package);

/** @brief Finds all detached UE payloads needed to make a migrated source
 * snapshot self-contained.
 * @param Files Nonempty source files sorted by case-sensitive relative path,
 * before appending virtual payloads.
 * @param PluginName GUID-derived plugin name, without slashes.
 * @param Required Receives each required raw payload identity and byte count
 * on success.
 * @param Error Receives a diagnostic on failure.
 * @validation Checks the source paths, package headers, trailer extents and
 * payload references.
 * @return False for unsupported or inconsistent source files. Leaves
 * Required unchanged on failure.
 */
MODCONTENTFORMAT_API bool CollectVirtualPayloads(TConstArrayView<FSourceFile> Files, const FString& PluginName,
                                                 TMap<FIoHash, uint64>& Required, FString& Error);

/** @brief Encodes the canonical source inventory and binds the portable graph
 * to that inventory.
 * @param Files Complete source files in path order.
 * @param Content Portable graph with contract and engine identity set by the
 * compiler.
 * @param Out Receives both sections only on success.
 * @param Error Receives the first diagnostic on failure.
 * @return False for a malformed or unrepresentable graph.
 */
MODCONTENTFORMAT_API bool EncodeContent(TConstArrayView<FSourceFile> Files, FPortableContent& Content,
                                        FPortablePayload& Out, FString& Error);

/** @brief Checks section framing, identity, inventory and all graph
 * references before specialization.
 * @param Payload Bounded archive sections.
 * @param PluginName Expected GUID-derived plugin name.
 * @param Out Receives a validated graph on success.
 * @param Error Receives the first diagnostic on failure.
 * @return Whether the entire graph and its source inventory were accepted.
 */
MODCONTENTFORMAT_API bool DecodeContent(const FPortablePayload& Payload, const FString& PluginName,
                                        FPortableContent& Out, FString& Error);
} // namespace ModContent
