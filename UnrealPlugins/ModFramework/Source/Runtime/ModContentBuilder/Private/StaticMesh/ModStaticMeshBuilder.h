// Copyright (c) 2026 Nelaric Contributors
/** @file ModStaticMeshBuilder.h
 * @brief Runtime specialization of static mesh geometry and secondary render
 * representations.
 */
#pragma once

#include "ModContentBuilder.h"

/// Native resource data produced off the game thread.
namespace ModContent
{
/** @brief Emits inline UE static mesh render data with the host's chosen
 * layout.
 * @param Slot Untrusted semantic arrays collected from the migrated mesh.
 * @param Profile Immutable host capabilities.
 * @param Out Receives an owned render data stream on success only.
 * @param Error First resource error on failure.
 * @return Whether all geometry, auxiliary resources and internal references
 * were accepted.
 */
bool BuildStaticMesh(const FResourceSlot& Slot, const FModPlatformProfile& Profile, FResourceArtifact& Out,
                     FString& Error);
} // namespace ModContent
