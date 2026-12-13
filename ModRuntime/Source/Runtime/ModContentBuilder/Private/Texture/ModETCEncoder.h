// Copyright (c) 2026 Nelaric Contributors
/** @file ModETCEncoder.h
 * @brief Native ETC2 color and EAC alpha encoders for mobile textures.
 */
#pragma once

#include "Math/Color.h"

/// Independent encoders for complete, edge-padded texture blocks.
namespace ModContent::Texture::Blocks
{
/** @brief Fits two ETC2 individual-mode subblocks to a color footprint.
 * @param Colors Sixteen row-major texels. Alpha is ignored.
 * @param Block Destination for the eight color bytes.
 */
void EncodeEtcColor(const FColor* Colors, uint8* Block);

/** @brief Fits the EAC alpha payload preceding an ETC2 color block.
 * @param Colors Sixteen row-major texels. Only alpha is used.
 * @param Block Destination for the eight alpha bytes.
 */
void EncodeEtcAlpha(const FColor* Colors, uint8* Block);
} // namespace ModContent::Texture::Blocks
