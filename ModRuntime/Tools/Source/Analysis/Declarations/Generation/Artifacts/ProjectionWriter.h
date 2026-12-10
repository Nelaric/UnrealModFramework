// Copyright (c) 2026 Nelaric Contributors
/** @file ProjectionWriter.h */
#pragma once

#include "Analysis/Declarations/Generation/API.h"
#include "Analysis/Declarations/Generation/APIType.h"
#include "Analysis/Declarations/Generation/Artifacts/Projection.h"
#include "Analysis/Declarations/Generation/GenerationModel.h"

#include <nlohmann/json.hpp>

namespace Mod::HeaderTool
{
using Json = nlohmann::json;

class ProjectionWriter
{
public:
	static Json APIJson(const GenerationModel& Model, const API& API);
	/// Builds the SDK projection and its versioned contract hashes.
	static Projection BuildProjection(GenerationModel& Model);

private:
	static Json TypeJson(const GenerationModel& Model, const APIType& Type);
	static Json DescribeTypes(GenerationModel& Model);
};
} // namespace Mod::HeaderTool
