// Copyright (c) 2026 Nelaric Contributors
/** @file ModSkeletalMeshBuilder.h
 * @brief Resolves skeletal mesh resources in the game.
 */
#pragma once

#include "ModContentBuilder.h"

/// Native game-side resource builders.
namespace ModContent
{
/** @brief Builds resident and streamable LODs without source UObjects.
 * @param Slot Vertex, section and deformation input.
 * @param Profile Captured GPU skin and rendering capabilities.
 * @param Out Receives cooked data when every LOD succeeds.
 * @param Error Receives the cause of the first failure.
 * @validation Checks counts, references and target representation.
 * @return True on success. Failure leaves Out unchanged.
 */
bool BuildSkeletalMesh(const FResourceSlot& Slot, const FModPlatformProfile& Profile, FResourceArtifact& Out,
                       FString& Error);
} // namespace ModContent
