// Copyright (c) 2026 Nelaric Contributors
/** @file ModTexturePixels.h
 * @brief Internal mip spans and pixel packing shared by resident and virtual
 * texture paths.
 */
#pragma once

#include "PixelFormat.h"
#include "Texture/ModTextureFormat.h"

/** @brief Worker-side texture image access, valid only during specialization
 * of one resource slot.
 */
namespace ModContent::Texture
{
/** @brief A validated, immutable plane span backed by the admitted archive or
 * an owned tile.
 */
struct FMipView
{
	/// Logical width in pixels without block padding.
	int32 Width;
	/// Logical height in pixels without block padding.
	int32 Height;
	/// Number of consecutive image planes.
	int32 Planes;
	/// Tightly packed, uncompressed samples.
	TConstArrayView<uint8> Bytes;
};

/// Mip views in block order followed by the shared tail, if present.
using FMips = TArray<FMipView, TInlineAllocator<MaxLevels>>;

/** @brief Computes the complete block storage size for the input plane
 * dimensions.
 * @param Format Device format selected from the captured capabilities.
 * @param Mip Logical dimensions, pixel data not required.
 * @pre Dimensions and format have passed layout checks.
 * @return Size in bytes including padding of partial blocks.
 */
int64 EncodedSize(EPixelFormat Format, const FMipView& Mip);

/** @brief Writes raw or block-compressed texels to an output already budgeted
 * by the caller.
 * @param Writer Output archive positioned at the start of the contiguous
 * payload.
 * @param Mip Validated physical tile or logical level.
 * @param Format Compatible GPU representation.
 * @param Desc Admitted texture description.
 * @param bDxt5Normals Whether the shader loads the normal's X component from
 * alpha.
 * @pre Every dimension, sample count and output length has been validated.
 */
void WritePixels(FArchive& Writer, const FMipView& Mip, EPixelFormat Format, const FDescription& Desc,
                 bool bDxt5Normals);
} // namespace ModContent::Texture
