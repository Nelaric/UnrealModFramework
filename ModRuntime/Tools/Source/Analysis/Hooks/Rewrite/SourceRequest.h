// Copyright (c) 2026 Nelaric Contributors
/** @file SourceRequest.h
 * @brief Carries inputs for a Hook source analysis run.
 * @details Part of ModTool's Hook analysis.
 */
#pragma once

#include <filesystem>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace Mod::SourceTool
{
namespace fs = std::filesystem;
/// Type used for JSON in Hook source analysis.
using Json = nlohmann::json;

/// The compilation database and analysis inputs for one source file.
struct SourceRequest
{
	/// Filesystem location for database used by the source request.
	fs::path Database;
	/// Filesystem location for resource dir used by the source request.
	fs::path ResourceDir;
	/// Filesystem location for source used by the source request.
	fs::path Source;
	/// Collection of analysis arguments tracked by the source request.
	std::vector<std::string> AnalysisArguments;
};
} // namespace Mod::SourceTool
