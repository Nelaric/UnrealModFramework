// Copyright (c) 2026 Nelaric Contributors
/** @file ModMaterialTemplate.h
 * @brief Resolves shader program imports and portable surfaces.
 */
#pragma once

#include "ModPortableContent.h"
#include "ModSurfaceLayout.h"

class UMaterialInterface;

/// Author-side shader graph matching for portable materials.
namespace Mod::Editor
{
/// Shader selector and the optional compact texture table it indexes.
struct FCompiledMaterial
{
	/// Portable program or exact installed shader reference.
	ModContent::FResourceSlot Slot;
	/// Zero entries preserve the complete UE reference table.
	FSurfaceLayout Layout;
};

/** @brief Resolves a shared program or compiles a portable surface.
 * @param Material Fully loaded material or static constant instance.
 * @param Compiled Receives the program and its texture bindings.
 * @param Error Diagnostic when no compatible host graph is available.
 * @pre The editor game thread owns the loaded material.
 * @validation Checks graph topology, shader settings, parameter layout
 * and texture order. All target and quality branches participate.
 * @return False aborts the Mod build.
 */
bool ResolveMaterialTemplate(UMaterialInterface& Material, FCompiledMaterial& Compiled, FString& Error);
} // namespace Mod::Editor
