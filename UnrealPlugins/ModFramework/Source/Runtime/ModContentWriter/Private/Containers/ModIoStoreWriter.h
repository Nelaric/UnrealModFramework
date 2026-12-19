// Copyright (c) 2026 Nelaric Contributors
/** @file ModIoStoreWriter.h
 * @brief Inputs to the offline IoStore writer in ModContentWriter.
 * @details The Zen linker owns object references and package serialization.
 * The writer owns chunk layout and package store addressing.
 */
#pragma once

#include "CoreMinimal.h"
#include "IO/IoChunkId.h"
#include "IO/PackageId.h"
#include "Misc/SecureHash.h"

/// Native artifact assembly after platform-specific resource compilation.
namespace ModContent
{
/// Linked Zen export bundle and the metadata needed to load its imports.
struct FZenPackageImage
{
	/// Canonical long package name under the Mod's registered root.
	FString PackageName;
	/// Staged .uasset or .umap path relative to the virtual build root.
	FString RelativePath;
	/// Complete Zen header and export data, excluding non-inline bulk data.
	TArray<uint8> Bytes;
	/// Dependency IDs in the exact order referenced by the Zen import map.
	TArray<FPackageId> ImportedPackages;
	/// Shader maps required by this package before its exports can run.
	TArray<FSHAHash> ShaderMapHashes;
	/// Soft package references for the optional container lookup table.
	TArray<FPackageId> SoftReferences;
};

/// One linked bulk or shader chunk associated with a prepared Mod.
struct FIoPayload
{
	/// Native chunk identity already assigned by the resource linker.
	FIoChunkId Id = FIoChunkId::InvalidChunkId;
	/// Complete uncompressed bytes of this chunk.
	TArray<uint8> Bytes;
	/// Virtual build-relative filename, empty for unnamed resources.
	FString RelativePath;
};

/** @brief Emits an indexed, single-partition IoStore pair.
 * @param PluginName GUID-based plugin name without slashes.
 * @param Packages Validated Zen package images for this Mod.
 * @param Chunks Additional bulk and shader payloads.
 * @param OutToc Empty binary archive for the .utoc bytes.
 * @param OutData Empty binary archive for the .ucas bytes.
 * @param Error Receives a diagnostic on failure.
 * @pre The linker has validated package internals and dependency closure.
 * Use distinct empty streams, independent of the inputs. The .ucas
 * stream must support files up to 64 GiB. The .utoc limit is 64 MiB.
 * @validation Checks namespace, membership, unique IDs, paths and sizes.
 * @failure Discard both outputs on failure. Caller owns both streams.
 * @return True when both outputs can be committed to the same artifact.
 */
bool WriteIoStore(const FString& PluginName, TConstArrayView<FZenPackageImage> Packages,
                  TConstArrayView<FIoPayload> Chunks, FArchive& OutToc, FArchive& OutData, FString& Error);
} // namespace ModContent
