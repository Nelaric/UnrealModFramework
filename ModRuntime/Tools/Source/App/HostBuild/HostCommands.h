// Copyright (c) 2026 Nelaric Contributors
/** @file HostCommands.h */
#pragma once

#include "App/HostBuild/CommandArguments.h"

namespace Mod::BuildTool
{
class HostCommands
{
public:
	/// Dispatches archive planning, compilation and link finalization.
	static int RunHostCommand(const CommandArguments& Command);
};
} // namespace Mod::BuildTool
