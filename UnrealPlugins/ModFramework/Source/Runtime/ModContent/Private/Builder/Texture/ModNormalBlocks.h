// Copyright (c) 2026 Nelaric Contributors
/** @file ModNormalBlocks.h
 * @brief Preserves the two tangent-space components of ASTC normals.
 */
#pragma once

#include "Math/Color.h"

/// Target texture block encoders.
namespace ModContent::Texture::Blocks
{
/** @brief Encodes one ASTC normal block.
 * @param Colors Sixteen source texels holding X in red and Y in green.
 * @param bDxt5Normals True when the target samples X from alpha.
 * @param Output Sixteen writable bytes.
 * @details The default layout supports both RG and RA shader reads.
 */
void EncodeNormalAstc(const FColor* Colors, bool bDxt5Normals, uint8* Output);
} // namespace ModContent::Texture::Blocks
