// Copyright (c) 2026 Nelaric Contributors
/** @file ModSkeletalMeshCompiler.h
 * @brief Exports portable skeletal geometry and morph data.
 */
#pragma once

#include "ModPortableContent.h"

/// Author-side resource compilers for the game SDK.
namespace Mod::Editor
{
/** @brief Serializes a skeletal object and its source resources.
 * @param Object Migrated skeletal mesh or morph target.
 * @param Properties Export archive that records name and object relocations.
 * @param AddResource Inserts a render-data marker into the export.
 * @param Error Receives a diagnostic on failure.
 * @pre Call on the editor game thread with a fully loaded asset.
 * @validation Checks source completeness, LOD topology and size limits.
 * @return False for any unrepresentable data. Discard partial exports.
 */
bool CompileSkeletalMesh(UObject& Object, FArchive& Properties,
                         TFunctionRef<bool(ModContent::FResourceSlot&&)> AddResource, FString& Error);
} // namespace Mod::Editor
