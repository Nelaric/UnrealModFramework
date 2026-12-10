// Copyright (c) 2026 Nelaric Contributors
/** @file CommandLine.h */
#pragma once

#include <string>
#include <vector>

namespace Mod::SourceTool
{
class CommandLine
{
public:
	/** @brief Runs a source tool command with its UTF-8 argv vector.
	 * @details Hook analysis writes a JSON result to stdout. The
	 * generate-host-link command writes the requested header to disk.
	 * @throws std::runtime_error for invalid commands or arguments.
	 */
	static int RunCommandLine(const std::vector<std::string>& Arguments);

private:
	static int PrintHelp();
	static int RunHostLinkCommand(const std::vector<std::string>& Arguments);
};
} // namespace Mod::SourceTool
