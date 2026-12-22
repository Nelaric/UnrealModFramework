// Copyright (c) 2026 Nelaric Contributors
/** @file ModTextureBuilder.h
 * @brief Native texture resource assembly for cooked game packages.
 */
#pragma once

#include "ModContentBuilder.h"

/// Worker-side implementations of the portable resource protocols.
namespace ModContent
{
/** @brief Adds the resolved pixel format and mip range to a cache key.
 * @param Slot Texture slot supplying the signed bias and texture group.
 * @param Profile Current host's device settings.
 * @param Fields Receives the mip range, resident tail and device format.
 * @param Error Receives the first unsupported device or resource setting.
 * @return True if the target can represent this texture.
 */
bool AppendTextureMipKey(const FResourceSlot& Slot, const FModPlatformProfile& Profile, TArray<FString>& Fields,
                         FString& Error);

/** @brief Selects a supported texture format and emits the native mip and
 * bulk serialization.
 * @param Slot Texture resource slot containing uncompressed pixel planes.
 * @param Profile Capabilities of the running renderer.
 * @param Out Receives the export stream, external mip or tile chunks
 * and resource-local name and bulk offset fixups.
 * @param Error Receives a diagnostic if a descriptor or device is
 * incompatible.
 * @validation Checks the full mip layout, precision, sizes and active RHI
 * support before allocation.
 * @return True after the entire payload has been encoded. Failure leaves Out
 * unchanged.
 */
bool BuildTexture(const FResourceSlot& Slot, const FModPlatformProfile& Profile, FResourceArtifact& Out,
                  FString& Error);
} // namespace ModContent
