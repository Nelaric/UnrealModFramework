// Copyright (c) 2026 Nelaric Contributors
/** @file EditorBuildOptions.h
 * @brief Carries the inputs selected for an Editor SDK build.
 * @details Part of ModTool's command-line interface.
 */
#pragma once

#include "SDK/Editor/EditorBuild.h"

#include <map>
#include <string>

namespace Mod::SDKTool
{
using Options = std::map<std::string, std::string>;

/// Carries the inputs selected for an Editor SDK build.
class EditorBuildOptions
{
public:
	/** @brief Converts validated arguments into an authoring Editor build request.
	 * @param Options Options controlling the current operation.
	 * @return Editor build result for editor build.
	 */
	static EditorBuild ReadEditorBuild(const Options& Options);
};
} // namespace Mod::SDKTool
