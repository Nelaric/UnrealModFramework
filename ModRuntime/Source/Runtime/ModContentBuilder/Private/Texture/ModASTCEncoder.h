// Copyright (c) 2026 Nelaric Contributors
/** @file ModASTCEncoder.h
 * @brief Packs a complete 4x4 ASTC LDR footprint.
 */
#pragma once

#include "Math/Color.h"

/// Native texture block encoders for the content builder.
namespace ModContent::Texture::Blocks
{
/** @brief Encodes one ASTC block using direct LDR endpoints.
 * @param Colors Sixteen texels in row-major order.
 * @param bAlpha Whether to preserve the supplied alpha channel.
 * @param Output Writable storage for one 16-byte ASTC block.
 * @pre The caller has replicated texels at any partial block edges.
 */
void EncodeAstc(const FColor* Colors, bool bAlpha, uint8* Output);

/** @brief Tries direct endpoints with a common weight for X and Y.
 * @param Colors Sixteen source texels holding X in red and Y in green.
 * @param bDxt5Normals Whether the shader reads X from alpha.
 * @param Limit Sum of squared errors of the independent planes.
 * @param Output Sixteen writable bytes, unchanged if the fit loses.
 * @return True if the shared plane improves the decoded normal.
 */
bool TryEncodeNormalLine(const FColor* Colors, bool bDxt5Normals, int32 Limit, uint8* Output);
} // namespace ModContent::Texture::Blocks
