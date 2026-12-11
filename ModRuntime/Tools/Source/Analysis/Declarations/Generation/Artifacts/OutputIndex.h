// Copyright (c) 2026 Nelaric Contributors
/** @file OutputIndex.h
 * @brief Indexes the files produced by a generation run.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include <nlohmann/json.hpp>
#include <string>

namespace Mod::HeaderTool
{
using Json = nlohmann::json;

/// Lists generated files and identifies the units intended for compilation.
struct OutputIndex
{
	/// Records the generated selected for the output index.
	Json Generated = Json::array();
	/// Records the compilation units selected for the output index.
	Json CompilationUnits = Json::array();
	/// Records the hashes selected for the output index.
	std::string Hashes;
};
} // namespace Mod::HeaderTool
