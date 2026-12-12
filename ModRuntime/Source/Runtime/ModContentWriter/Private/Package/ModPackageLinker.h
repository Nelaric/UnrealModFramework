// Copyright (c) 2026 Nelaric Contributors
/** @file ModPackageLinker.h
 * @brief Links materialized object streams for the Legacy and Zen package
 * writers.
 * @details Runtime package indices never contain an authoring process
 * address or name pool identifier.
 */
#pragma once

#include "CoreMinimal.h"
#include "Serialization/CustomVersion.h"
#include "UObject/ObjectResource.h"

/// Target-native package linking and output.
namespace ModContent
{
struct FPortablePackage;

/** @brief A single owned, linked package image. Writers may run on workers
 * without reading UObjects.
 */
struct FLinkedPackage
{
	/// Fully qualified virtual package name, including the Mod's namespace.
	FString PackageName;
	/// Cooked flags shared between the header and the export serializer.
	uint32 PackageFlags = 0;
	/// Versioned protocols used by the export streams.
	FCustomVersionContainer CustomVersions;
	/// Stable package-local names. Number suffixes are encoded at reference sites.
	TArray<FName> Names;
	/// Soft package references for backends which provide package-store metadata.
	TArray<FName> SoftReferences;
	/// Index -1 maps to the first import. The outer chain ends at a package.
	TArray<FObjectImport> Imports;
	/// Index 1 maps to the first export. SerialOffset is relative to Payload.
	TArray<FObjectExport> Exports;
	/// Four EDL dependency groups per export, addressed by FirstExportDependency.
	TArray<FPackageIndex> Dependencies;
	/// Cooked bulk descriptors. External payload offsets are relative to Bulk.
	TArray<FObjectDataResource> Resources;
	/// Contiguous export bytes without the header or the legacy terminal tag.
	TArray<uint8> Payload;
	/// External bulk bytes ordered by the corresponding resource descriptors.
	TArray<uint8> Bulk;
	/** @brief Virtual base for absolute export stream positions, zero when no
	 * rebasing is required.
	 */
	int32 CookedHeaderSize = 0;
};

/** @brief Resolves package-local relocations and dependency groups for native
 * loading.
 * @param Source Validated portable package with all target resources
 * materialized.
 * @param Out Receives a complete owned package on success.
 * @param Error Receives a diagnostic on failure.
 * @pre DecodeContent admitted the graph. The caller validated its host
 * contract and stream schemas.
 * @validation Checks installed versions, native name collisions and
 * post-specialization byte bounds.
 * @failure Leaves Out unchanged.
 * @return True when the linked tables are ready for backend-specific layout
 * checks.
 */
bool LinkPackage(const FPortablePackage& Source, FLinkedPackage& Out, FString& Error);
} // namespace ModContent
