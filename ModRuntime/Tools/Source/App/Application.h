// Copyright (c) 2026 Nelaric Contributors
/** @file Application.h
 * @brief Entry point for the ModTool command line.
 * @details Part of ModTool's command-line interface.
 */
#pragma once

#include <span>
#include <string>
#include <vector>

namespace Mod::Tools
{
/// Selects the command group for a UTF-8 command line.
class Application
{
public:
	/** @brief Dispatches to the selected native tool group.
	 * @param Argv UTF-8 program path followed by arguments, or empty for help.
	 * @return Group command status, 0 for outer help/version and 1 for an
	 * unknown group.
	 * @details The first argument selects header, source, build or sdk.
	 * Top-level help and version use stdout. Diagnostics use stderr.
	 */
	static int Run(const std::vector<std::string>& Argv);

private:
	/** @brief Writes the unified command usage to stdout.
	 * @return The help command's success status.
	 */
	static int ShowHelp();
	/** @brief Writes the unified application version to stdout.
	 * @return The version command's success status.
	 */
	static int ShowVersion();

	/** @brief Scans declarations or generates the artifacts for a target.
	 * @param Arguments Command and operands following the header selector.
	 * @return Header command status. Invalid requests may throw.
	 */
	static int RunHeader(std::span<const std::string> Arguments);
	/** @brief Analyzes Hook sources or writes host link witnesses.
	 * @param Arguments Command and operands following the source selector.
	 * @return Source command status. Invalid requests may throw.
	 */
	static int RunSource(std::span<const std::string> Arguments);
	/** @brief Runs a host build, metadata handoff, or inspection command.
	 * @param Arguments Command and operands following the build selector.
	 * @return Build command status. Invalid requests may throw.
	 */
	static int RunBuild(std::span<const std::string> Arguments);
	/** @brief Runs an SDK build, publication, or inspection command.
	 * @param Arguments Command and operands following the sdk selector.
	 * @return SDK command status. Invalid requests may throw.
	 */
	static int RunSDK(std::span<const std::string> Arguments);
};
} // namespace Mod::Tools
