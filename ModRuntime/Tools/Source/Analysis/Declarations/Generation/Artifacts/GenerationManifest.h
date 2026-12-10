// Copyright (c) 2026 Nelaric Contributors
/** @file GenerationManifest.h */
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

class GenerationManifest
{
public:
	/// Records the generation's input fingerprints, outputs and identities.
	static Json MakeManifest(const GenerationModel& Model, const GeneratedBatch& Batch);

private:
	static constexpr const char* GeneratorVersion = "0.6.0-ubt-host";
	static InputIndex DescribeInputs(const GenerationModel& Model);
	static OutputIndex DescribeOutputs(const Files& Files);
	static Json DescribeWatches(const GenerationModel& Model);
};
} // namespace Mod::HeaderTool
