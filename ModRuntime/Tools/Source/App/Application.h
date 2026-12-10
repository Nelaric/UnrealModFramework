// Copyright (c) 2026 Nelaric Contributors
/** @file Application.h */
#pragma once

#include <string>
#include <vector>

namespace Mod::Tools
{
/// Dispatches ModTool and legacy executable names to the same commands.
class Application
{
public:
	/**
	 * @brief Dispatches a UTF-8 command line and returns the command's exit
	 * status.
	 * @param Arguments Process arguments with the executable path at index zero.
	 * @return The selected command's status. An unknown group or command failure
	 * returns 1.
	 */
	static int Run(const std::vector<std::string>& Arguments);
};
} // namespace Mod::Tools
