// Copyright (c) 2026 Nelaric Contributors
/** @file ProjectionWriter.h
 * @brief Writes the generated views exposed to author code.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Generation/API.h"
#include "Analysis/Declarations/Generation/APIType.h"
#include "Analysis/Declarations/Generation/Artifacts/Projection.h"
#include "Analysis/Declarations/Generation/GenerationModel.h"

#include <nlohmann/json.hpp>

namespace Mod::HeaderTool
{
using Json = nlohmann::json;

/// Writes the generated views exposed to author code.
class ProjectionWriter
{
public:
	/** @brief Handles API JSON for the projection writer.
	 * @param Model Model supplied for the current operation.
	 * @param API API supplied for the current operation.
	 * @return JSON result for API JSON.
	 */
	static Json APIJson(const GenerationModel& Model, const API& API);
	/** @brief Builds the SDK projection and its versioned contract hashes.
	 * @param Model Model supplied for the current operation.
	 * @return Projection result for projection.
	 */
	static Projection BuildProjection(GenerationModel& Model);

private:
	/** @brief Handles type JSON for the projection writer.
	 * @param Model Model supplied for the current operation.
	 * @param Type API type supplied to the projection writer.
	 * @return JSON result for type JSON.
	 */
	static Json TypeJson(const GenerationModel& Model, const APIType& Type);
	/** @brief Describes the types for the projection writer.
	 * @param Model Model supplied for the current operation.
	 * @return JSON result for describe types.
	 */
	static Json DescribeTypes(GenerationModel& Model);
};
} // namespace Mod::HeaderTool
