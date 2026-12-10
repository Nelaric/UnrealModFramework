// Copyright (c) 2026 Nelaric Contributors
/** @file HostCommands.h
 * @brief Dispatches native host compilation and artifact commands.
 * @details Part of ModTool's command-line interface.
 */
#pragma once

#include "App/HostBuild/CommandArguments.h"

namespace Mod::BuildTool
{
/// Dispatches native host compilation and artifact commands.
class HostCommands
{
public:
	/** @brief Dispatches archive planning, compilation and link finalization.
	 * @param Command Command supplied for the current operation.
	 * @return Run host command value produced by the operation.
	 */
	static int RunHostCommand(const CommandArguments& Command);
};
} // namespace Mod::BuildTool
