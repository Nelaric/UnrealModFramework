// Copyright (c) 2026 Nelaric Contributors
/** @file Executable.h
 * @brief Resolves executable paths for host tool invocation.
 * @details Part of ModTool's platform adapters.
 */
#pragma once

#include <filesystem>
#include <string>
#include <string_view>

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
};
} // namespace Mod::BuildTool
