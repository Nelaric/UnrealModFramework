// Copyright (c) 2026 Nelaric Contributors
/** @file ModMaterialBuilder.h
 * @brief Resolves symbolic shader imports using the running host.
 */
#pragma once

#include "ModContentBuilder.h"

/// Platform specialization for exact material template imports.
namespace ModContent
{
/** @brief Retains frozen shader maps for eligible host templates.
 * @param Profile Host snapshot containing the active render platform.
 * @pre The game thread has captured the RHI and library settings.
 * @post The profile owns references to maps for available templates.
 * No material UObjects are retained or accessed from worker threads.
 */
void CaptureMaterialMaps(FModPlatformProfile& Profile);

/** @brief Adds shader selection and native layout to a cache identity.
 * @param Profile Captured output of CaptureMaterialMaps.
 * @param Fields Receives the settings that affect material resources.
 */
void MaterialSettings(const FModPlatformProfile& Profile, TArray<FString>& Fields);

/** @brief Writes target-native material resources for a program import.
 * @param Slot Exact template binding record from the author SDK.
 * @param Profile Frozen target settings captured on the game thread.
 * @param Out Receives a complete inline resource span on success.
 * @param Error Receives the first selection or serialization failure.
 * @validation Requires an exact binding match and native shader resources
 * for the target renderer. No incoming image is passed to the renderer.
 * @return False leaves Out unchanged and fails package preparation.
 */
bool BuildMaterial(const FResourceSlot& Slot, const FModPlatformProfile& Profile, FResourceArtifact& Out,
                   FString& Error);
} // namespace ModContent
