// Copyright (c) 2026 Nelaric Contributors
/** @file ModVirtualTexture.h
 * @brief Encodes virtual page tables and their physical tile chunks.
 */
#pragma once

#include "ModContentBuilder.h"
#include "ModTexturePixels.h"

/// Device-native virtual texture pages for a single authored layer.
namespace ModContent::Texture
{
/// A populated Morton address and the input plane it samples.
struct FVirtualPage
{
	/// Global address at this mip level.
	uint32 Address;
	/// Index of the source block mip or shared tail image.
	int32 View;
};

/// Sparse grid used by both the directory and the chunk encoder.
struct FVirtualGrid
{
	/// Logical tile columns, including cells without a source.
	uint32 Width = 0;
	/// Logical tile rows, including cells without a source.
	uint32 Height = 0;
	/// First address after the padded square.
	uint32 End = 0;
	/// Occupied addresses in Morton order.
	TArray<FVirtualPage> Pages;
};

/// Validated source coordinates and exact native chunk sizes.
struct FVirtualTexturePlan
{
	/// Upper bound for the directory, run tables and chunk descriptors.
	int64 Metadata = 0;
	/// External pixels, including their chunk headers.
	int64 Bulk = 0;
	/// Logical texel width after device mip selection.
	uint32 Width = 0;
	/// Logical texel height after device mip selection.
	uint32 Height = 0;
	/// Level directories starting at the first retained mip.
	TArray<FVirtualGrid> Grids;
	/// External sizes of independent levels and the shared mip tail.
	TArray<uint32> ChunkSizes;
	/// Starting offset of each level inside its chunk.
	TArray<uint32> ChunkBases;
	/// Source image providing the fallback color.
	int32 FallbackView = INDEX_NONE;
};

/** @brief Places virtual texture pages into native chunks.
 * @param Desc Validated virtual surface and border settings.
 * @param Levels Complete source views in wire order.
 * @param First Highest resolution retained by this device.
 * @param Format Device pixel representation.
 * @param Plan Receives the directory, page references and byte budgets.
 * @return True when all populated tiles fit in the native storage budget.
 */
bool PlanVirtualTexture(const FDescription& Desc, TConstArrayView<FMipView> Levels, int32 First, EPixelFormat Format,
                        FVirtualTexturePlan& Plan);

/** @brief Writes the native page directory and external tile chunks.
 * @param Output Native export archive backed by Artifact.Bytes.
 * @param Artifact Receives external pixels and resource-local offsets.
 * @param Desc Validated single-layer virtual surface and border settings.
 * @param Levels Complete source views in wire order.
 * @param Plan Validated page references for the selected mip range.
 * @param Format Compatible device format.
 * @param bDxt5Normals Whether shaders decode normal X from alpha.
 * @pre The builder has checked both budgets from PlanVirtualTexture.
 * @return False for invalid fallback colors or failed chunk writes.
 */
bool WriteVirtualTexture(FArchive& Output, FResourceArtifact& Artifact, const FDescription& Desc,
                         TConstArrayView<FMipView> Levels, const FVirtualTexturePlan& Plan, EPixelFormat Format,
                         bool bDxt5Normals);
} // namespace ModContent::Texture
