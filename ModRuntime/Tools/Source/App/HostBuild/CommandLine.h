// Copyright (c) 2026 Nelaric Contributors
/** @file CommandLine.h */
#pragma once

#include "App/HostBuild/CommandArguments.h"

#include <string>
#include <vector>

namespace Mod::BuildTool
{
class CommandLine
{
public:
	/// Parses host-build arguments and dispatches a command or prints usage.
	static int RunCommandLine(const std::vector<std::string>& Arguments);

private:
	struct Command;

	static void PrintHelp();
	static const Command& FindCommand(const std::string& Name);
	static CommandArguments ParseOptions(const std::vector<std::string>& Arguments, const Command& Route);
};
} // namespace Mod::BuildTool
