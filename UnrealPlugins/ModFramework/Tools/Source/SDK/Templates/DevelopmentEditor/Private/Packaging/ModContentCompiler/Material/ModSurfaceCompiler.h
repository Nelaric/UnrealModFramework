// Copyright (c) 2026 Nelaric Contributors
/** @file ModSurfaceCompiler.h
 * @brief Extracts expressions from opaque and additive materials.
 */
#pragma once

#include "CoreMinimal.h"

class UMaterial;

/// SDK material serialization.
namespace Mod::Editor
{
struct FCompiledMaterial;

/** @brief Compiles a lit or emissive surface against its installed shader.
 * @param Material Authored base material with editor expressions.
 * @param Compiled Receives the template, expressions and bindings.
 * @param Error Receives a diagnostic on failure.
 * @pre Called on the editor game thread.
 * @details Numeric outputs share expression nodes. Channel selections
 * retain the original parameter binding, including its alpha channel.
 * @validation Checks shader settings, output pins and masks, global
 * parameter names and cached defaults, plus every platform and
 * quality branch.
 * @return True if the template can represent the complete material.
 */
bool CompileSurface(UMaterial& Material, FCompiledMaterial& Compiled, FString& Error);
} // namespace Mod::Editor
