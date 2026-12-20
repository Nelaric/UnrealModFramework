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
/** @brief Merges Blueprint declarations and optional host catalogs.
 * @param Model Receives declarations, inputs and the host snapshot.
 * @param Snapshot Saved Editor export, or an empty path to skip it.
 * @validation Checks the export version and declaration identities.
 * HostContentDigest validates the catalogs after API generation.
 * @throws std::runtime_error For invalid exports or unreadable inputs.
 * @throws nlohmann::json::exception For malformed JSON fields.
 */
void Merge(GenerationModel& Model, const fs::path& Snapshot);
} // namespace Mod::HeaderTool::BlueprintExports
