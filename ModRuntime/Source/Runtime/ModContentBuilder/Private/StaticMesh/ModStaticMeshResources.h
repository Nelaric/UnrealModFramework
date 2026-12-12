// Copyright (c) 2026 Nelaric Contributors
/** @file ModStaticMeshResources.h
 * @brief Native UE 5.6 render record helpers shared by independent static
 * mesh builders.
 */
#pragma once

#include "ModContentBuilder.h"
#include "Serialization/BulkData.h"

/// Implementation details of the inline static mesh image.
namespace ModContent::StaticMeshBuilder
{
/** @brief Marks runtime fields retained by this archive without requiring an
 * editor cooking target.
 * @param Ar Native output archive.
 * @param ClassBits Class-specific omissions for this subrecord.
 * @param bRender Whether the optional subrecord contains a render payload.
 */
inline void WriteStripFlags(FArchive& Ar, uint8 ClassBits = 0, bool bRender = true)
{
	// UE 5.6 masks: editor-only = 1, audio/visual = 2, data needed to cook = 4.
	uint8 Mask = bRender ? 5 : 7;
	Ar << Mask << ClassBits;
}

/** @brief Emits 32-bit uncompressed inline bulk metadata and its bounded byte
 * stream.
 * @param Ar Native package body, without an external bulk map.
 * @param Bytes Validated canonical data, kept next to its metadata for
 * reliable offline reads.
 * @pre The enclosing package uses the inline metadata protocol for every
 * bulk record.
 */
inline void WriteInlineBytes(FArchive& Ar, TArray<uint8>& Bytes)
{
	// Both UE loaders recalculate the offset from the current export position for inline data.
	uint32 Flags = BULKDATA_ForceInlinePayload;
	int32 Count = Bytes.Num();
	int64 Offset = 0;
	Ar << Flags << Count << Count << Offset;
	if (Count)
	{
		Ar.Serialize(Bytes.GetData(), Count);
	}
}

/** @brief Reconstructs the hierarchical mesh when the target supports Nanite.
 * @param Source Slot archive positioned at the optional hierarchy.
 * @param Native Destination immediately after the inlined LOD count.
 * @param Profile Host feature support snapshot.
 * @param Error Failure diagnostic.
 * @return False on any invalid hierarchy or page. Discard the partial image
 * on failure.
 */
bool BuildNanite(FArchive& Source, FArchive& Native, const FModPlatformProfile& Profile, FString& Error);

/** @brief Rebuilds card and distance field data from the portable lighting
 * description.
 * @param Source Slot archive positioned at the lighting records.
 * @param Native Destination positioned after the ray tracing proxy.
 * @param LodCount Previously validated number of LODs.
 * @param Profile Host feature support snapshot.
 * @param Error Failure diagnostic.
 * @return False on invalid bounds or references. Discard the partial image
 * on failure.
 */
bool BuildLighting(FArchive& Source, FArchive& Native, int32 LodCount, const FModPlatformProfile& Profile,
                   FString& Error);
} // namespace ModContent::StaticMeshBuilder
