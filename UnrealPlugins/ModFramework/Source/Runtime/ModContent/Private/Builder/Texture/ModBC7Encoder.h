// Copyright (c) 2026 Nelaric Contributors
/** @file ModBC7Encoder.h
 * @brief Encodes high-quality color texture blocks for BC7 targets.
 */
#pragma once

#include "Math/Color.h"

/// Independent encoders for row-major 4x4 texture blocks.
namespace ModContent::Texture::Blocks
{
/** @brief Fits a BC7 block using joint or independent index planes.
 * @param Colors Sixteen row-major source texels.
 * @param bAlpha Preserve the source alpha channel when true.
 * @param[out] Output Sixteen bytes in BC7 bitstream order.
 * @pre The caller provides a complete block and writable output.
 * @post Opaque blocks and binary alpha masks keep their exact alpha.
 * @details All fitting storage is private to the calling worker.
 */
void EncodeBC7(const FColor* Colors, bool bAlpha, uint8* Output);
} // namespace ModContent::Texture::Blocks
