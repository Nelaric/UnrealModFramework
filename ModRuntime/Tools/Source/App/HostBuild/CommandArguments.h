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
	/** @brief Name by which this record is identified in ModTool's command-line
	 * interface.
	 */
	const std::string& Name;
	/// Lookup table for options maintained by the command arguments.
	std::map<std::string, std::string> Options;
};
} // namespace Mod::BuildTool
