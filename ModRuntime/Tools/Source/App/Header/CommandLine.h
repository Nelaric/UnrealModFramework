// Copyright (c) 2026 Nelaric Contributors
/** @file CommandLine.h */
#pragma once

#include <ostream>
#include <string>
#include <vector>

namespace Mod::HeaderTool
{
class CommandLine
{
public:
	/** @brief Runs a header tool command with its UTF-8 argv vector.
	 * @details scan uses stdout for its JSON report and stderr for located
	 * diagnostics. generate publishes the files named by its build request.
	 * @throws std::runtime_error for an unknown command or invalid arguments.
	 */
	static int RunCommandLine(const std::vector<std::string>& Arguments);

private:
	/// Writes command-line usage without accessing project files.
	static void PrintHelp(std::ostream& Output);
};
} // namespace Mod::HeaderTool
