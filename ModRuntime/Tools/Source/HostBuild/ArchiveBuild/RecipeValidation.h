// Copyright (c) 2026 Nelaric Contributors
/** @file RecipeValidation.h
 * @brief Validates the recipe before compiling the host archive.
 * @details Part of ModTool's host build tools.
 */
#pragma once

#include "HostBuild/ArchiveBuild/Request.h"

#include <nlohmann/json.hpp>
#include <string_view>

namespace Mod::BuildTool
{
using Json = nlohmann::json;

/// Validates the recipe before compiling the host archive.
class RecipeValidation
{
public:
	/** @brief Validates the command shape before any compiler or archiver can run.
	 * @param Request Inputs already selected for this operation.
	 * @param Name Name supplied for the current operation.
	 */
	static void ValidateRecipe(Request& Request, std::string_view Name);

private:
	/** @brief Handles contains marker for the recipe validation.
	 * @param Arguments Arguments supplied to the selected tool or process.
	 * @param Marker Marker supplied for the current operation.
	 * @return Whether the recipe validation accepted the requested operation.
	 */
	static bool ContainsMarker(const Json& Arguments, std::string_view Marker);
};
} // namespace Mod::BuildTool
