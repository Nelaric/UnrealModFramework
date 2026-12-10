// Copyright (c) 2026 Nelaric Contributors
/** @file BuildRecipe.h */
#pragma once

#include "Host/ProcessRunner.h"
#include "HostBuild/ArchiveBuild/Request.h"

#include <filesystem>
#include <map>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace Mod::BuildTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

/// Prepares compiler and archive invocations from validated recipes.
class BuildRecipe
{
public:
	static Platform::ProcessRequest
	PrepareRecipe(const Request& Request, std::string_view Name, const fs::path& Response,
	              const std::map<std::string, std::string>& Values, const std::vector<fs::path>& Objects = {},
	              const std::string& LinkWitness = {}, const std::vector<std::string>& LeadingArguments = {});

private:
	static std::vector<std::string> ExpandArguments(const Json& Recipe,
	                                                const std::map<std::string, std::string>& Values,
	                                                const std::vector<fs::path>& Objects = {});
};
} // namespace Mod::BuildTool
