// Copyright (c) 2026 Nelaric Contributors
/** @file Command.h
 * @brief Describes the command entry points exposed by ModTool.
 * @details Part of ModTool's command-line interface.
 */
#pragma once

#include <string>
#include <vector>

/// Dispatches ModTool commands from UTF-8 arguments.
namespace Mod::Tools
{
/// Command entry point consuming a UTF-8 argument vector in argv order.
class ICommand
{
public:
	/// Releases resources owned by the command.
	virtual ~ICommand() = default;
	/** @brief Runs the operation selected by the application.
	 * @param Arguments Tool name followed by command and command arguments, or
	 * an empty vector for top-level help.
	 * @validation Command groups validate their own argument syntax.
	 * @return Process exit status to report to the command's caller.
	 */
	virtual int Invoke(const std::vector<std::string>& Arguments) const = 0;
};
} // namespace Mod::Tools
