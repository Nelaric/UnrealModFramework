// Copyright (c) 2026 Nelaric Contributors
/** @file ModMaterialCompiler.h
 * @brief Compiles materials that inherit or import host shader programs.
 */
#pragma once

#include "ModPortableContent.h"

/// Material compilation for migrated author packages.
namespace Mod::Editor
{
/** @brief Serializes a material and its runtime parameter cache.
 * @param Object Fully loaded material interface in the migrated package.
 * @param Properties Portable archive that records object and name fixups.
 * @param AddResource Sink for exact graph and static permutation imports.
 * @param Error Diagnostic naming the rejected object or its dependency.
 * @pre The game thread owns the staged object and its loaded parent chain.
 * @validation Requires a persistent hierarchy and an equivalent host
 * program when the material needs its own shader maps. The enclosing
 * compiler verifies external object references against the host.
 * @failure Discard the package and all partial writes on failure.
 * @return True when the complete material export was captured.
 */
bool CompileMaterial(UObject& Object, FArchive& Properties, TFunctionRef<bool(ModContent::FResourceSlot&&)> AddResource,
                     FString& Error);
} // namespace Mod::Editor
