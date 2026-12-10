// Copyright (c) 2026 Nelaric Contributors
/** @file Projection.h
 * @brief Describes the API model projected into the author SDK.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include <nlohmann/json.hpp>
#include <string>

namespace Mod::HeaderTool
{
using Json = nlohmann::json;

/// Holds the public SDK view together with the identities it publishes.
struct Projection
{
	/// Records the contract selected for the projection.
	Json Contract;
	/// Records the sources selected for the projection.
	Json Sources = Json::array();
	/// Records the lifecycle selected for the projection.
	Json Lifecycle;
	/// Records the lifecycle export selected for the projection.
	std::string LifecycleExport;
	/// Digest of the contract input.
	std::string ContractHash;
	/// Digest of the projection input.
	std::string ProjectionHash;
};
} // namespace Mod::HeaderTool
