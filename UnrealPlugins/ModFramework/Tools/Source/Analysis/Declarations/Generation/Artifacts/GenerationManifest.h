// Copyright (c) 2026 Nelaric Contributors
/** @file GenerationManifest.h
 * @brief Builds the manifest accompanying generated artifacts.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Generation/Artifacts/GeneratedBatch.h"
#include "Analysis/Declarations/Generation/GenerationModel.h"

#include <nlohmann/json.hpp>

namespace Mod::HeaderTool
{
using Json = nlohmann::json;

/// Builds the manifest accompanying generated artifacts.
class GenerationManifest
{
public:
	/** @brief Records the generation's input fingerprints, outputs and identities.
	 * @param Model Model supplied for the current operation.
	 * @param Batch Batch supplied for the current operation.
	 * @return JSON result for manifest.
	 */
	static Json MakeManifest(const GenerationModel& Model, const GeneratedBatch& Batch);

private:
	/// Written into the manifest for consumers of this generation format.
	static constexpr const char* GeneratorVersion = "0.6.0-ubt-host";
};
} // namespace Mod::HeaderTool
