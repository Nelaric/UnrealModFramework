// Copyright (c) 2026 Nelaric Contributors
/** @file GenerationManifest.h
 * @brief Builds the manifest accompanying generated artifacts.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Generation/Artifacts/GeneratedBatch.h"
#include "Analysis/Declarations/Generation/Artifacts/InputIndex.h"
#include "Analysis/Declarations/Generation/Artifacts/OutputIndex.h"
#include "Analysis/Declarations/Generation/GenerationModel.h"

#include <map>
#include <nlohmann/json.hpp>
#include <string>

namespace Mod::HeaderTool
{
using Json = nlohmann::json;
using Files = std::map<std::string, std::string>;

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
	/// Address of the generator version accessed through the generation manifest.
	static constexpr const char* GeneratorVersion = "0.6.0-ubt-host";
	/** @brief Describes the inputs for the generation manifest.
	 * @param Model Model supplied for the current operation.
	 * @return Input index result for describe inputs.
	 */
	static InputIndex DescribeInputs(const GenerationModel& Model);
	/** @brief Describes the outputs for the generation manifest.
	 * @param Files Files supplied for the current operation.
	 * @return Output index result for describe outputs.
	 */
	static OutputIndex DescribeOutputs(const Files& Files);
	/** @brief Describes the watches for the generation manifest.
	 * @param Model Model supplied for the current operation.
	 * @return JSON result for describe watches.
	 */
	static Json DescribeWatches(const GenerationModel& Model);
};
} // namespace Mod::HeaderTool
