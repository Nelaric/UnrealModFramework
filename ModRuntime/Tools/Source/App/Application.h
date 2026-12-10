// Copyright (c) 2026 Nelaric Contributors
/** @file Application.h
 * @brief Shared CLI entry for ModTool and the legacy tool names.
 * @details Part of ModTool's command-line interface.
 */
#pragma once

#include <string>
#include <vector>

namespace Mod::Tools
{
/// Selects the command group for a UTF-8 command line.
class Application
{
public:
	/** @brief Dispatches to the selected native tool group.
	 * @param Arguments UTF-8 argv, including the executable name at index 0.
	 * @return Group command status, 0 for outer help/version and 1 for an
	 * unknown group.
	 * @details A legacy executable name selects its group. Otherwise the
	 * first argument selects header, source, build or sdk. Outer help and
	 * version use stdout. Outer diagnostics use stderr.
	 */
	static int Run(const std::vector<std::string>& Arguments);
};
} // namespace Mod::Tools
