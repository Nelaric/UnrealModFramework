// Copyright (c) 2026 Nelaric Contributors
/** @file ModSurfaceCompiler.h
 * @brief Extracts portable expressions from opaque surface materials.
 */
#pragma once

#include "ModPortableContent.h"

class UMaterial;

/// SDK material serialization.
namespace Mod::Editor
{
/** @brief Compiles a lit or emissive surface against its installed shader.
 * @param Material Authored base material with editor expressions.
 * @param Slot Receives the symbolic template and expressions.
 * @param Error Receives a diagnostic on failure.
 * @pre Called on the editor game thread.
 * @validation Checks shader settings, all graph connections, masks,
 * global parameter names and cached defaults, plus every platform
 * and quality branch.
 * @return True if the template can represent the complete material.
 */
bool CompileSurface(UMaterial& Material, ModContent::FResourceSlot& Slot, FString& Error);
} // namespace Mod::Editor
