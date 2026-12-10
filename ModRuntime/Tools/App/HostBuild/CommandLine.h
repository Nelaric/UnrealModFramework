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
	/** @brief Routes a host build command using its UTF-8 argv vector.
	 * @details Arguments include argv[0]. Each route declares the complete
	 * set of required name/value pairs. The result is its process exit code.
	 * @throws std::runtime_error for an unknown route or invalid options.
	 */
	static int RunCommandLine(const std::vector<std::string>& Arguments);

private:
	struct Command;

	static void PrintHelp();
	static const Command& FindCommand(const std::string& Name);
	static CommandArguments ParseOptions(const std::vector<std::string>& Arguments, const Command& Route);
};
} // namespace Mod::BuildTool
