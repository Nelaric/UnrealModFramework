// Copyright (c) 2026 Nelaric Contributors
/** @file ProjectionWriter.h
 * @brief Writes the generated views exposed to author code.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Generation/APIExport.h"
#include "Analysis/Declarations/Generation/GenerationModel.h"

#include <nlohmann/json.hpp>
#include <string>

namespace Mod::HeaderTool
{
using Json = nlohmann::json;

/// Carries the contract, public SDK projection and their release digests.
struct SDKContractProjection
{
	/// Versioned export contract consumed by host and SDK tools.
	Json Contract;
	/// Source diagnostics kept alongside the contract.
	Json Sources = Json::array();
	/// Optional native author lifecycle model.
	Json Lifecycle;
	/// Serialized lifecycle model emitted with the generated SDK.
	std::string LifecycleExport;
	/// Digest of the contract input.
	std::string ContractHash;
	/// Digest of the public contract projection.
	std::string ProjectionHash;
};

/// Serializes the host contract and the SDK projection.
class ProjectionWriter
{
public:
	/** @brief Handles API JSON for the projection writer.
	 * @param Model Model supplied for the current operation.
	 * @param API API supplied for the current operation.
	 * @return JSON result for API JSON.
	 */
	static Json APIJson(const GenerationModel& Model, const APIExport& API);
	/** @brief Builds the SDK projection and its versioned contract hashes.
	 * @param Model Model supplied for the current operation.
	 * @return Contract metadata and hashes used by both host and SDK emitters.
	 */
	static SDKContractProjection BuildProjection(GenerationModel& Model);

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
