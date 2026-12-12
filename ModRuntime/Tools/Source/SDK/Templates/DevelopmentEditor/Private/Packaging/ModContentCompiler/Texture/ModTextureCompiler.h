// Copyright (c) 2026 Nelaric Contributors
/** @file ModTextureCompiler.h
 * @brief Extracts color-managed pixel planes and user-authored mip chains.
 */
#pragma once

#include "ModPortableContent.h"

/// SDK asset adapters operating on migrated author packages.
namespace Mod::Editor
{
/** @brief Writes a render target description or a texture and its mips.
 * @param Object Migrated texture asset from the object graph.
 * @param Properties Cook-aware portable object archive.
 * @param AddResource Appends the slot and one relocation to this export.
 * @param Error Receives an actionable diagnostic on failure.
 * @pre Call on the game thread while the source package is loaded.
 * @validation Checks source layout, mip geometry, storage bounds and
 * preprocessing results.
 * @return True when all properties and required mips were recorded.
 * @failure Discard the uncommitted export and its resources.
 */
bool CompileTexture(UObject& Object, FArchive& Properties, TFunctionRef<bool(ModContent::FResourceSlot&&)> AddResource,
                    FString& Error);
} // namespace Mod::Editor
