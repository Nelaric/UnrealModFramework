// Copyright (c) 2026 Nelaric Contributors
/** @file CommandOptions.h
 * @brief Reads CLI options used by the SDK tool group.
 * @details Part of ModTool's command-line interface.
 */
#pragma once

#include <filesystem>
#include <map>
#include <string>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;
using Options = std::map<std::string, std::string>;

/// Loads CLI options used by the SDK tool group.
class CommandOptions
{
public:
	/** @brief Decodes a required option as a filesystem path.
	 * @param Options Options controlling the current operation.
	 * @param Key Key used to identify the entry within the current scope.
	 * @return Path to the option path.
	 */
	static fs::path OptionPath(const Options& Options, const char* Key);
	/** @brief Handles result path for the command options.
	 * @param Options Options controlling the current operation.
	 * @return Path to the result path.
	 */
	static fs::path ResultPath(const Options& Options);
};
} // namespace Mod::SDKTool
