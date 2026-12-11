// Copyright (c) 2026 Nelaric Contributors
/** @file BuildRecipe.h
 * @brief Defines the reproducible steps and inputs for a host build.
 * @details Part of ModTool's host build tools.
 */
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
	/** @brief Prepares the recipe used by native host archive verification.
	 * @param Request Inputs already selected for this operation.
	 * @param Name Name supplied for the current operation.
	 * @param Response Response supplied for the current operation.
	 * @param Values Values supplied for the current operation.
	 * @param Objects Objects supplied for the current operation.
	 * @param LinkWitness Link witness supplied for the current operation.
	 * @param LeadingArguments Leading arguments supplied for the current
	 * operation.
	 * @return Process request result for prepare recipe.
	 */
	PrepareRecipe(const Request& Request, std::string_view Name, const fs::path& Response,
	              const std::map<std::string, std::string>& Values, const std::vector<fs::path>& Objects = {},
	              const std::string& LinkWitness = {}, const std::vector<std::string>& LeadingArguments = {});

private:
	/** @brief Expands the arguments for the build recipe.
	 * @param Recipe Recipe supplied for the current operation.
	 * @param Values Values supplied for the current operation.
	 * @param Objects Objects supplied for the current operation.
	 * @return The expand arguments selected for native host archive verification.
	 */
	static std::vector<std::string> ExpandArguments(const Json& Recipe,
	                                                const std::map<std::string, std::string>& Values,
	                                                const std::vector<fs::path>& Objects = {});
};
} // namespace Mod::BuildTool
