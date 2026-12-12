// Copyright (c) 2026 Nelaric Contributors
/** @file ModPerPlatformBuilder.h
 * @brief Materializes versioned scalar overrides in native tagged property
 * streams.
 */
#pragma once

#include "ModContentBuilder.h"

/// Runtime builders for portable asset data.
namespace ModContent
{
/** @brief Selects the current game's value for a per-platform scalar
 * property.
 * @param Slot Platform-specific alternatives captured by the author SDK.
 * @param Profile Active game target determined by the host.
 * @param Out Receives a native cooked flag and one fixed-width value.
 * @param Error Diagnostic on an incompatible target or invalid property
 * record.
 * @validation Validates the complete slot, including alternatives for other
 * platforms.
 * @return True when the selected value is ready to link. Failure leaves Out
 * unchanged.
 */
bool BuildPerPlatform(const FResourceSlot& Slot, const FModPlatformProfile& Profile, FResourceArtifact& Out,
                      FString& Error);
} // namespace ModContent
