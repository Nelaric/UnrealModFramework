// Copyright (c) 2026 Nelaric Contributors
/** @file ModAnimationBuilder.h
 * @brief Builds native animation streams from versioned curve and skeletal
 * track inputs.
 */
#pragma once

#include "ModContentBuilder.h"

/// Native resource builders that run after Mod admission.
namespace ModContent
{
/** @brief Validates animation inputs and builds engine-readable compressed
 * data.
 * @param Slot Animation resource containing platform-independent samples.
 * @param Profile Host platform and serialization contract selected before
 * dispatch.
 * @param Out Receives complete native animation bytes and name relocations
 * on success.
 * @param Error Receives a diagnostic on failure.
 * @pre The host has validated the owner export and its codec settings.
 * @return True if all tracks and curves have compatible, bounded encodings.
 * @failure Leaves Out untouched. The enclosing Mod build must stop.
 */
bool BuildAnimation(const FResourceSlot& Slot, const FModPlatformProfile& Profile, FResourceArtifact& Out,
                    FString& Error);
} // namespace ModContent
