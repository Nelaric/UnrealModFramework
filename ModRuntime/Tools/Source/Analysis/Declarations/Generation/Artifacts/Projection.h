// Copyright (c) 2026 Nelaric Contributors
/** @file Projection.h */
#pragma once

#include <nlohmann/json.hpp>
#include <string>

namespace Mod::HeaderTool
{
using Json = nlohmann::json;

/// Holds the public SDK view together with the identities it publishes.
struct Projection
{
	Json Contract;
	Json Sources = Json::array();
	Json Lifecycle;
	std::string LifecycleExport;
	std::string ContractHash;
	std::string ProjectionHash;
};
} // namespace Mod::HeaderTool
