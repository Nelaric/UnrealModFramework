// Copyright (c) 2026 Nelaric Contributors
/** @file ModETCEncoder.h
 * @brief Native ETC2 color and EAC alpha encoders for mobile textures.
 */
#pragma once

#include "Math/Color.h"

/// Independent encoders for complete, edge-padded texture blocks.
namespace ModContent::Texture::Blocks
{
/** @brief Selects an ETC2 color mode and split for one footprint.
 * @details Compares individual and differential fits by total
 * squared error after byte expansion and selector saturation.
 * @param Colors Sixteen row-major texels. Alpha is ignored.
 * @param Block Destination for the eight color bytes.
 * @pre The caller supplies a complete block and writable output.
 * @post Differential base codes and sums fit in five bits.
 */
void EncodeEtcColor(const FColor* Colors, uint8* Block);

/** @brief Fits the EAC alpha payload preceding an ETC2 color block.
 * @param Colors Sixteen row-major texels. Only alpha is used.
 * @param Block Destination for the eight alpha bytes.
 */
void EncodeEtcAlpha(const FColor* Colors, uint8* Block);
} // namespace ModContent::Texture::Blocks
