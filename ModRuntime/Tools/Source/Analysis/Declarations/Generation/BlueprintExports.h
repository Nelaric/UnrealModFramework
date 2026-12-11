// Copyright (c) 2026 Nelaric Contributors
/** @file BlueprintExports.h
 * @brief Maps the reflected Blueprint export catalog into generation.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Generation/GenerationModel.h"

/// Translates the Editor's Blueprint inventory into declaration inputs.
namespace Mod::HeaderTool::BlueprintExports
{
/** @brief Merges exported Blueprint functions and extensions from the
 * snapshot.
 * @param Model Model supplied for the current operation.
 * @param Snapshot Snapshot supplied for the current operation.
 */
void Merge(GenerationModel& Model, const fs::path& Snapshot);
} // namespace Mod::HeaderTool::BlueprintExports
