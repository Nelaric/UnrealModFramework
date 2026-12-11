// Copyright (c) 2026 Nelaric Contributors
/** @file CommandLine.h
 * @brief Dispatches SDK validation, generation, and publication commands.
 * @details Part of ModTool's command-line interface.
 */
#pragma once

#include "App/Command.h"

#include <map>
#include <string>
#include <vector>

/// Validates build artifacts and generates the author SDK.
namespace Mod::SDKTool
{
using Options = std::map<std::string, std::string>;

/// Dispatches SDK validation, generation, and publication commands.
class CommandLine final : public Tools::ICommand
{
public:
	/** @brief Validates the command schema before invoking the requested SDK
	 * action.
	 * @param Arguments Arguments supplied to the selected tool or process.
	 * @return Exit status reported to the command caller.
	 */
	int Invoke(const std::vector<std::string>& Arguments) const override;

private:
	struct Command;

	/** @brief Prints the help for the command line.
	 * @return Exit status reported to the command caller.
	 */
	static int PrintHelp();
	/** @brief Looks up the command used by author SDK generation.
	 * @param Name Name supplied for the current operation.
	 * @return Reference to the command.
	 */
	static const Command& FindCommand(const std::string& Name);
	/** @brief Parses the options for the command line.
	 * @param Arguments Arguments supplied to the selected tool or process.
	 * @param Route Route supplied for the current operation.
	 * @return Options result for options.
	 */
	static Options ParseOptions(const std::vector<std::string>& Arguments, const Command& Route);
};
} // namespace Mod::SDKTool
