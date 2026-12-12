// Copyright (c) 2026 Nelaric Contributors
/** @file ModStaticMeshCompiler.h
 * @brief Gathers mesh LOD data before platform layout selection.
 */
#pragma once

#include "ModPortableContent.h"

/// Editor-only constructors of portable resources used by the development SDK.
namespace Mod::Editor
{
/** @brief Exports mesh fields, references and a static mesh resource slot.
 * @param Object Loaded non-template UStaticMesh.
 * @param Properties Archive for package-local object and name references.
 * @param AddResource Inserts a slot marker at the current archive position.
 * @param Error Receives the failure diagnostic.
 * @pre Call on the game thread after namespace migration.
 * @return False if any LOD or required representation cannot be exported.
 * @failure Discard the package if export fails.
 */
bool CompileStaticMesh(UObject& Object, FArchive& Properties,
                       TFunctionRef<bool(ModContent::FResourceSlot&&)> AddResource, FString& Error);
} // namespace Mod::Editor
