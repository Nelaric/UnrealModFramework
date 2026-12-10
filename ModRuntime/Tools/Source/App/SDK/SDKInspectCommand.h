// Copyright (c) 2026 Nelaric Contributors
/** @file SDKInspectCommand.h
 * @brief Exposes SDK artifact inspection through the CLI.
 * @details Part of ModTool's command-line interface.
 */
#pragma once

#include <map>
#include <string>

namespace Mod::SDKTool
{
using Options = std::map<std::string, std::string>;

/// Provides SDK artifact inspection through the CLI.
class SDKInspectCommand
{
public:
	/** @brief Reports the published SDK identity using its manifest.
	 * @param Options Options controlling the current operation.
	 * @return Inspect SDK command value produced by the operation.
	 */
	static int InspectSDKCommand(const Options& Options);
};
} // namespace Mod::SDKTool
