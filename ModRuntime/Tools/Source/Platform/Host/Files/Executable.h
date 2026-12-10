// Copyright (c) 2026 Nelaric Contributors
/** @file Executable.h
 * @brief Resolves executable paths for host tool invocation.
 * @details Part of ModTool's platform adapters.
 */
#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace Mod::BuildTool
{
namespace fs = std::filesystem;

/// Resolves executable paths for host tool invocation.
class Executable
{
public:
	/** @brief Returns the actual executable, independently of argv or PATH lookup.
	 * @return Path to the executable path.
	 */
	static fs::path ExecutablePath();
	/** @brief Handles file name for the executable.
	 * @param Name Name supplied for the current operation.
	 * @return Text result for file name.
	 */
	static std::string FileName(std::string_view Name);
	/** @brief Reports whether the current value is mod tool.
	 * @param Program Program supplied for the current operation.
	 * @return True when the mod tool condition holds.
	 */
	static bool IsModTool(const fs::path& Program);
	/** @brief Returns the tool arguments associated with the executable.
	 * @param Program Program supplied for the current operation.
	 * @param Group Group supplied for the current operation.
	 * @param Arguments Arguments supplied to the selected tool or process.
	 * @return The tool arguments selected for the native host tools.
	 */
	static std::vector<std::string> ToolArguments(const fs::path& Program, std::string_view Group,
	                                              std::vector<std::string> Arguments);
};
} // namespace Mod::BuildTool
