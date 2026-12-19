// Copyright (c) 2026 Nelaric Contributors
/** @file ModMaterialTemplate.h
 * @brief Resolves shader program imports and portable surfaces.
 */
#pragma once

#include "ModPortableContent.h"

class UMaterialInterface;

/// Author-side shader graph matching for portable materials.
namespace Mod::Editor
{
/** @brief Resolves a shared program or compiles a portable surface.
 * @param Material Fully loaded material or static constant instance.
 * @param Slot Receives the program selector and any surface expressions.
 * @param Error Diagnostic when no compatible host graph is available.
 * @pre The editor game thread owns the loaded material.
 * @validation Checks graph topology, shader settings, parameter layout
 * and texture order. All target and quality branches participate.
 * @return False leaves the slot unchanged and aborts the Mod build.
 */
bool ResolveMaterialTemplate(UMaterialInterface& Material, ModContent::FResourceSlot& Slot, FString& Error);
} // namespace Mod::Editor
