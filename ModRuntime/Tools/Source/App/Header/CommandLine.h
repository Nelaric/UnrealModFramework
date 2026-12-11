// Copyright (c) 2026 Nelaric Contributors
/** @file CommandLine.h
 * @brief Dispatches and validates declaration analysis commands.
 * @details Part of ModTool's command-line interface.
 */
#pragma once

#include "App/Command.h"

#include <ostream>
#include <string>
#include <vector>

/// Scans native exports and produces the resolved host contract.
namespace Mod::HeaderTool
{
/// Dispatches and validates declaration analysis commands.
class CommandLine final : public Tools::ICommand
{
public:
	/** @brief Runs a header tool command with its UTF-8 argv vector.
	 * @details scan uses stdout for its JSON report and stderr for located
	 * diagnostics. generate publishes the files named by its build request.
	 * @throws std::runtime_error for an unknown command or invalid arguments.
	 * @param Arguments Arguments supplied to the selected tool or process.
	 * @return Exit status reported to the command caller.
	 */
	int Invoke(const std::vector<std::string>& Arguments) const override;

private:
	/** @brief Writes command-line usage without accessing project files.
	 * @param Output Destination for the ostream.
	 */
	static void PrintHelp(std::ostream& Output);
};
} // namespace Mod::HeaderTool
