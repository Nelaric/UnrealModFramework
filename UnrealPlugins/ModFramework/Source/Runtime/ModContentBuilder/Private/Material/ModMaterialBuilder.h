// Copyright (c) 2026 Nelaric Contributors
/** @file ModMaterialBuilder.h
 * @brief Resolves symbolic shader imports using the running host.
 */
#pragma once

#include "ModContentBuilder.h"
#include "UObject/SoftObjectPath.h"

/// Platform specialization for approved material template imports.
namespace ModContent
{
/** @brief Resolves one shader request without loading an object.
 * @param Slot Exact template import or portable surface program.
 * @param bVirtualTexturing Whether the device builds virtual pages.
 * @param Owner Receives the canonical template object name.
 * @param Key Receives the shared template digest. Parameter names
 * remain part of the per-resource identity.
 * @param Error Receives the first malformed input.
 * @validation The template must match the surface binding type.
 * @return True when the request is ready for registry lookup.
 */
bool GetMaterialRequest(const FResourceSlot& Slot, bool bVirtualTexturing, FString& Owner, FString& Key,
                        FString& Error);

/** @brief Validates the runtime materials selected by the host registry.
 * @param Profile Active target and destination for resident resources.
 * @param Requests Digests of the expected material bindings.
 * @param Paths Streamed material paths in registry lookup order.
 * @param Error Receives the first incompatible binding.
 * @return True for a complete snapshot on the game thread.
 */
bool CaptureMaterialMaps(FModPlatformProfile& Profile, const TMap<FString, FString>& Requests,
                         TConstArrayView<FSoftObjectPath> Paths, FString& Error);

/** @brief Selects native material streams from trusted host packages.
 * @param Profile Renderer and resident material identities.
 * @param IsCancelled Deadline and cancellation query.
 * @param Error Receives the first resource failure.
 * @return True for a complete snapshot or an empty catalog.
 */
bool PrepareMaterialStreams(FModPlatformProfile& Profile, TFunctionRef<bool()> IsCancelled, FString& Error);

/** @brief Adds shader selection and native layout to a cache identity.
 * @param Profile Captured output of CaptureMaterialMaps.
 * @param Fields Receives the settings that affect material resources.
 */
void MaterialSettings(const FModPlatformProfile& Profile, TArray<FString>& Fields);

/** @brief Writes target-native material resources for a program import.
 * @param Slot Exact binding or portable surface with optional authored
 * parameter names from the SDK.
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
