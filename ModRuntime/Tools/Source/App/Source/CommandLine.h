// Copyright (c) 2026 Nelaric Contributors
/** @file CommandLine.h
 * @brief Dispatches source-analysis and Hook rewriting commands.
 * @details Part of ModTool's command-line interface.
 */
#pragma once

#include "App/Command.h"

#include <string>
#include <vector>

/// Resolves Hook source sites and writes their generated replacements.
namespace Mod::SourceTool
{
/// Dispatches source-analysis and Hook rewriting commands.
class CommandLine final : public Tools::ICommand
{
public:
	/** @brief Runs a source tool command with its UTF-8 argv vector.
	 * @details Hook analysis writes a JSON result to stdout. The
	 * generate-host-link command writes the requested header to disk.
	 * @throws std::runtime_error for invalid commands or arguments.
	 * @param Arguments Arguments supplied to the selected tool or process.
	 * @return Exit status reported to the command caller.
	 */
	int Invoke(const std::vector<std::string>& Arguments) const override;

private:
	/** @brief Prints the help for the command line.
	 * @return Exit status reported to the command caller.
	 */
	static int PrintHelp();
	/** @brief Runs the host link command for the command line.
	 * @param Arguments Arguments supplied to the selected tool or process.
	 * @return Exit status reported to the command caller.
	 */
	static int RunHostLinkCommand(const std::vector<std::string>& Arguments);
};
} // namespace Mod::SourceTool
