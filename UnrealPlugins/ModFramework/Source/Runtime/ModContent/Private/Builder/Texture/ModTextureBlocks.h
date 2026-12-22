// Copyright (c) 2026 Nelaric Contributors
/** @file ModTextureBlocks.h
 * @brief Internal fixed-footprint block encoders for target texture
 * resources.
 */
#pragma once

#include "PixelFormat.h"
#include "Texture/ModTextureFormat.h"

/// Worker-side texture encoders for admitted, dimension-checked mip planes.
namespace ModContent::Texture
{
/** @brief Encodes block-compressed mip planes directly into caller-owned
 * storage.
 * @param Format Selected device format, BC1, BC3, BC4, BC5, ETC2 or ASTC
 * 4x4.
 * @param Width Logical width in pixels.
 * @param Height Logical height in pixels.
 * @param Planes Number of complete two-dimensional slices.
 * @param Source Tight BGRA8 or G8 input.
 * @param Usage Whether the color texture needs an alpha channel.
 * @param bDxt5Normals Whether normal X is stored in alpha for an AG shader.
 * @param Output Fixed-size destination for all blocks in these planes.
 * @pre The builder validated the source and allocated exactly the selected
 * block footprint.
 */
void EncodeBlocks(EPixelFormat Format, int32 Width, int32 Height, int32 Planes, TConstArrayView<uint8> Source,
                  EUsage Usage, bool bDxt5Normals, TArrayView<uint8> Output);
} // namespace ModContent::Texture
