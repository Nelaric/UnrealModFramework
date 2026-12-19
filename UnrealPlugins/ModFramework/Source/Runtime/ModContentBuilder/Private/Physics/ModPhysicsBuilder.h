// Copyright (c) 2026 Nelaric Contributors
/** @file ModPhysicsBuilder.h
 * @brief Converts portable collision geometry into the runtime bulk format
 * used by UE.
 */
#pragma once

#include "ModContentBuilder.h"

/// Host resource specialization.
namespace ModContent
{
/** @brief Builds inline Chaos or navigation data on a worker without loading
 * UObjects.
 * @param Slot Collision resource, including the shape discriminator and
 * source buffers.
 * @param Profile Immutable runtime capabilities captured on the game thread.
 * @param Out Replaced with one inline format container and its name fixup on
 * success.
 * @param Error Receives a diagnostic on failure.
 * @pre The package linker uses inline bulk metadata and an empty data
 * resource map.
 * @return False for a malformed or incompatible input. Out is untouched on
 * failure.
 */
bool BuildPhysics(const FResourceSlot& Slot, const FModPlatformProfile& Profile, FResourceArtifact& Out,
                  FString& Error);
} // namespace ModContent
