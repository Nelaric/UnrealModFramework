// Copyright (c) 2026 Nelaric Contributors
/** @file InputIndex.h
 * @brief Indexes inputs that contribute to the generated contract.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include <nlohmann/json.hpp>

namespace Mod::HeaderTool
{
using Json = nlohmann::json;

/// Captures the source and dependency records used to validate a batch.
struct InputIndex
{
	/// Records the dependencies selected for the input index.
	Json Dependencies = Json::array();
	/// Records the files selected for the input index.
	Json Files = Json::array();
};
} // namespace Mod::HeaderTool
