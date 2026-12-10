// Copyright (c) 2026 Nelaric Contributors
/** @file SourceRequest.h */
#pragma once

#include <filesystem>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace Mod::SourceTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

/// The compilation database and analysis inputs for one source file.
struct SourceRequest
{
	fs::path Database;
	fs::path ResourceDir;
	fs::path Source;
	std::vector<std::string> AnalysisArguments;
};
} // namespace Mod::SourceTool
