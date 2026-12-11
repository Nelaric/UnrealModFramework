// Copyright (c) 2026 Nelaric Contributors
/** @file CommandLine.h
 * @brief Dispatches CLI operations for the host build group.
 * @details Part of ModTool's command-line interface.
 */
#pragma once

#include "App/Command.h"
#include "App/HostBuild/CommandArguments.h"

#include <string>
#include <vector>

namespace Mod::BuildTool
{
/// Dispatches CLI operations for the host build group.
class CommandLine final : public Tools::ICommand
{
public:
	/** @brief Routes a host build command using its UTF-8 argv vector.
	 * @details Arguments include argv[0]. Each route declares the complete
	 * set of required name/value pairs. The result is its process exit code.
	 * @throws std::runtime_error for an unknown route or invalid options.
	 * @param Arguments Arguments supplied to the selected tool or process.
	 * @return Exit status reported to the command caller.
	 */
	int Invoke(const std::vector<std::string>& Arguments) const override;

private:
	struct Command;

	/// Prints the help for the command line.
	static void PrintHelp();
	/** @brief Looks up the command used by ModTool's command-line interface.
	 * @param Name Name supplied for the current operation.
	 * @return Reference to the command.
	 */
	static const Command& FindCommand(const std::string& Name);
	/** @brief Parses the options for the command line.
	 * @param Arguments Arguments supplied to the selected tool or process.
	 * @param Route Route supplied for the current operation.
	 * @return Command arguments result for options.
	 */
	static CommandArguments ParseOptions(const std::vector<std::string>& Arguments, const Command& Route);
};
} // namespace Mod::BuildTool
