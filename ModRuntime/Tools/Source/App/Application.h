// Copyright (c) 2026 Nelaric Contributors
/** @file Application.h
 * @brief Entry point and dispatch for the ModTool command line.
 */
#pragma once

#include <span>
#include <string>

/// Coordinates invocation, business dispatch and process exit status.
namespace Mod::Tools
{
enum class CommandId;
struct CommandDefinition;
struct GroupDefinition;
class ParsedOptions;

/// Runs ModTool with the UTF-8 arguments supplied by the platform entry point.
class Application
{
public:
	/** @brief Runs a command, displays scoped help, or prints the version.
	 * @param Argv UTF-8 program path
	 * followed by its arguments, or empty for help.
	 * @return 64 for syntax errors, or the exit status of the
	 * action performed.
	 */
	static int Run(std::span<const std::string> Argv);

private:
	/** @brief Prints scoped usage to stdout.
	 * @param Group Selected group, or null when showing application help.

	 * * @param Command Selected command, or null when showing broader help.
	 * @return The status of writing the
	 * usage.
	 */
	static int ShowHelp(const GroupDefinition* Group, const CommandDefinition* Command);
	/** @brief Prints the application version to stdout.
	 * @return The status of writing the version.
	 */
	static int ShowVersion();

	/** @brief Dispatches declaration scanning, snapshot validation or target generation.
	 * @param Command Selected
	 * header operation.
	 * @param Arguments Validated options of that operation.
	 * @return The status of the
	 * header operation. Business errors may throw.
	 */
	static int RunHeader(CommandId Command, const ParsedOptions& Arguments);
	/** @brief Analyzes the Hook sources and writes the requested JSON report.
	 * @param Arguments Validated Hook
	 * analysis options.
	 * @return The status of the source operation. Business errors may throw.
	 */
	static int RunSource(const ParsedOptions& Arguments);
	/** @brief Dispatches a host build, metadata handoff or artifact inspection.
	 * @param Command Selected build
	 * operation.
	 * @param Arguments Validated options of that operation.
	 * @return The status of the build
	 * operation. Business errors may throw.
	 */
	static int RunBuild(CommandId Command, const ParsedOptions& Arguments);
	/** @brief Dispatches an SDK build, publication or inspection.
	 * @param Command Selected SDK operation.
	 *
	 * @param Arguments Validated options of that operation.
	 * @return The status of the SDK operation. Business
	 * errors may throw.
	 */
	static int RunSDK(CommandId Command, const ParsedOptions& Arguments);
};
} // namespace Mod::Tools
