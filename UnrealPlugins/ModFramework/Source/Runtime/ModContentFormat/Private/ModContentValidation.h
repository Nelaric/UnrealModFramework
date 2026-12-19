// Copyright (c) 2026 Nelaric Contributors
/** @file ModContentValidation.h
 * @brief Bounds and graph checks for the ModContentFormat wire protocol.
 */
#pragma once

#include "CoreMinimal.h"

/// Portable content checks shared by the encoder and decoder.
namespace ModContent
{
struct FPortableContent;

/// Allocation ceilings for individual tables and aggregate host work.
namespace Limits
{
/// Maximum number of packages in a portable archive.
inline constexpr int32 MaxPackages = 65536;
/// Maximum number of plain names per package.
inline constexpr int32 MaxNames = 1048576;
/// Maximum number of import symbols per package.
inline constexpr int32 MaxImports = 262144;
/// Maximum number of exports in the entire graph.
inline constexpr int32 MaxExports = 262144;
/// Maximum number of custom serialization revisions per package.
inline constexpr int32 MaxVersions = 4096;
/// Maximum number of soft references per package.
inline constexpr int32 MaxSoftReferences = 262144;
/// Maximum number of resource slots per package.
inline constexpr int32 MaxResources = 262144;
/// Maximum number of registry tags on one asset.
inline constexpr int32 MaxAssetTags = 4096;
/// Maximum number of explicit dependencies in one list.
inline constexpr int32 MaxDependencies = 524288;
/// Maximum number of fixups in one export.
inline constexpr int32 MaxRelocations = 4194304;
/// Maximum encoded length of an asset tag value in UTF-8 bytes.
inline constexpr int32 MaxTagValueBytes = 1024 * 1024;
/// Maximum byte length of other UTF-8 strings.
inline constexpr int32 MaxStringBytes = 4096;
/// Maximum decoded table and string storage in bytes, excluding blobs.
inline constexpr int32 MaxAllocation = 256 * 1024 * 1024;
} // namespace Limits

/** @brief Rejects malformed or unresolvable portable package graphs.
 * @param Content Immutable graph built locally or decoded from an archive.
 * @param Error Receives a diagnostic on failure.
 * @pre The codec limits all allocations before decoding untrusted bytes.
 * @validation Checks identity, symbols, ownership, fixups and ordering
 * of resource and native loader operations across the archive.
 * @warning The host validates external symbols, custom serialization and
 * program semantics against its own contract before materialization.
 * @return True if the graph is structurally valid. Does not mutate it.
 */
bool ValidateGraph(const FPortableContent& Content, FString& Error);
} // namespace ModContent
