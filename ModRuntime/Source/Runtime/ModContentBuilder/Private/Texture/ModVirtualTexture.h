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
/// Separate storage requirements for one native virtual texture.
struct FVirtualTextureSize
{
	/// Upper bound for the directory, run tables and chunk descriptors.
	int64 Metadata = 0;
	/// Exact length of the external chunks, including their headers.
	int64 Bulk = 0;
	/// Number of levels backed by pages before the shorter axis ends.
	int32 TiledLevels = 0;
	/// Independent large levels followed by one shared mip tail.
	int32 Chunks = 0;
};

/** @brief Accounts for virtual page tables and external chunks.
 * @param Desc Validated virtual surface and border settings.
 * @param Levels Validated, nonempty mip pyramid after level stripping.
 * @param Format Device pixel representation.
 * @return Separate byte budgets for export data and external pixels.
 */
FVirtualTextureSize VirtualTextureBound(const FDescription& Desc, TConstArrayView<FMipView> Levels,
                                        EPixelFormat Format);

/** @brief Writes the native page directory and external tile chunks.
 * @param Output Native export archive backed by Artifact.Bytes.
 * @param Artifact Receives external pixels and resource-local offsets.
 * @param Desc Validated single-layer virtual surface and border settings.
 * @param Levels Nonempty mip pyramid after level stripping.
 * @param Format Compatible device format.
 * @param bDxt5Normals Whether shaders decode normal X from alpha.
 * @pre The builder has checked both budgets from VirtualTextureBound.
 * @return False for invalid fallback colors or failed chunk writes.
 */
bool WriteVirtualTexture(FArchive& Output, FResourceArtifact& Artifact, const FDescription& Desc,
                         TConstArrayView<FMipView> Levels, EPixelFormat Format, bool bDxt5Normals);
} // namespace ModContent::Texture
