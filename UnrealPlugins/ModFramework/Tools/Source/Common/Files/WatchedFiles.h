// Copyright (c) 2026 Nelaric Contributors
/** @file WatchedFiles.h
 * @brief Tracks the files whose changes can affect a tool result.
 * @details Part of ModTool's shared native utilities.
 */
#pragma once

#include <filesystem>
#include <vector>

namespace Mod::Tools
{
namespace fs = std::filesystem;

/// Selects source and configuration inputs that invalidate generated files.
class WatchedFiles
{
public:
	/** @brief Reports whether the current value is source file.
	 * @param Path Filesystem path supplied as path for the watched files.
	 * @return True when the source file condition holds.
	 */
	static bool IsSourceFile(const fs::path& Path);
	/** @brief Reports whether the current value is excluded directory.
	 * @param Path Filesystem path supplied as path for the watched files.
	 * @return True when the excluded directory condition holds.
	 */
	static bool IsExcludedDirectory(const fs::path& Path);

	/** @brief Collects the source files for the watched files.
	 * @param Pending Pending supplied for the current operation.
	 * @return The source files selected for ModTool's shared native utilities.
	 */
	static std::vector<fs::path> CollectSourceFiles(std::vector<fs::path> Pending);

	/** @brief Collects the config files for the watched files.
	 * @param Root Filesystem directory supplied as root for the watched files.
	 * @return The config files selected for ModTool's shared native utilities.
	 */
	static std::vector<fs::path> CollectConfigFiles(const fs::path& Root);
};
} // namespace Mod::Tools
