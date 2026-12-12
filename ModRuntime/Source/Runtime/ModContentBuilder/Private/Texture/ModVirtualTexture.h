// Copyright (c) 2026 Nelaric Contributors
/** @file ModVirtualTexture.h
 * @brief Encodes virtual page tables and their physical tile chunks.
 */
#pragma once

#include "ModTexturePixels.h"

/// Device-native virtual texture pages for a single authored layer.
namespace ModContent::Texture
{
/** @brief Accounts for the virtual tile grids, worst-case sparse runs and
 * inline chunks.
 * @param Desc Validated virtual surface and border settings.
 * @param Levels Validated, nonempty mip pyramid, after any level stripping.
 * @param Format Device pixel representation.
 * @return Upper bound in bytes for all virtual pages and their indexing
 * metadata.
 */
int64 VirtualTextureBound(const FDescription& Desc, TConstArrayView<FMipView> Levels, EPixelFormat Format);

/** @brief Writes the page directory and one inline, hash-bound tile chunk per
 * resolution.
 * @param Output Output archive, backed by Bytes.
 * @param Bytes Owned export span for computing each chunk hash.
 * @param Desc Validated single-layer virtual surface and border settings.
 * @param Levels Nonempty mip pyramid, after any level stripping.
 * @param Format Compatible device format.
 * @param bDxt5Normals Whether shaders decode normal X from the alpha
 * channel.
 * @pre The builder has checked VirtualTextureBound before allocating the
 * destination.
 * @return False if the input contains a non-finite fallback color or a write
 * fails.
 */
bool WriteVirtualTexture(FArchive& Output, TArray<uint8>& Bytes, const FDescription& Desc,
                         TConstArrayView<FMipView> Levels, EPixelFormat Format, bool bDxt5Normals);
} // namespace ModContent::Texture
