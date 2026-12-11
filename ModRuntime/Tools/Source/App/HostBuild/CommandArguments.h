// Copyright (c) 2026 Nelaric Contributors
/** @file CommandArguments.h
 * @brief Reads the positional and named host-build command inputs.
 * @details Part of ModTool's command-line interface.
 */
#pragma once

#include <map>
#include <string>

/// Drives host compilation and verifies the resulting artifacts.
namespace Mod::BuildTool
{
/// Parsed options and the selected host-build command.
struct CommandArguments
{
	/// Selected command name retained through execution by shared runners.
	std::string Name;
	/// Validated values indexed by their command-line option spelling.
	std::map<std::string, std::string> Options;
};
} // namespace Mod::BuildTool
