// Copyright (c) 2026 Nelaric Contributors
/** @file ModBCEncoder.h
 * @brief Internal BC1, BC3, BC4 and BC5 block encoders.
 */
#pragma once

#include "Math/Color.h"

/// Independent encoders for row-major 4x4 texture blocks.
namespace ModContent::Texture::Blocks
{
/** @brief Encodes the four-color RGB portion of BC1 or BC3.
 * @param Colors Sixteen input texels. Alpha is ignored.
 * @param[out] Output Eight bytes of little-endian block storage.
 * @pre The caller supplies a complete block and writable output.
 * @post The first RGB565 endpoint exceeds the second.
 */
void EncodeColor(const FColor* Colors, uint8* Output);

/** @brief Encodes a BC3 alpha block or one BC4 or BC5 component.
 * @param Colors Sixteen input texels.
 * @param Channel The unsigned byte component to encode.
 * @param[out] Output Eight bytes of little-endian block storage.
 * @pre The caller supplies a complete block, a valid color member
 * pointer and writable output.
 */
void EncodeChannel(const FColor* Colors, uint8 FColor::*Channel, uint8* Output);
} // namespace ModContent::Texture::Blocks
