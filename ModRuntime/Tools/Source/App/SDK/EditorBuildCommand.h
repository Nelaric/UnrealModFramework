// Copyright (c) 2026 Nelaric Contributors
/** @file EditorBuildCommand.h
 * @brief Runs the Editor SDK build requested through the CLI.
 * @details Part of ModTool's command-line interface.
 */
#pragma once

#include <map>
#include <string>

namespace Mod::SDKTool
{
using Options = std::map<std::string, std::string>;

/// Coordinates the Editor SDK build requested through the CLI.
class EditorBuildCommand
{
public:
	/** @brief Builds the authoring Editor plugin from the supplied toolchain
	 * paths.
	 * @param Options Options controlling the current operation.
	 * @return Editor command value produced by the operation.
	 */
	static int BuildEditorCommand(const Options& Options);
};
} // namespace Mod::SDKTool
