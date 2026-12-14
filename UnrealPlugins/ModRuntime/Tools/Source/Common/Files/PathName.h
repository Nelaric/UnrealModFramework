// Copyright (c) 2026 Nelaric Contributors
/** @file PathName.h
 * @brief Applies the portable path-name conventions shared by the tools.
 * @details Part of ModTool's shared native utilities.
 */
#pragma once

#include <filesystem>
#include <string>

namespace Mod::Tools
{
namespace fs = std::filesystem;

/// Applies the portable path-name conventions shared by the tools.
class PathName
{
public:
	/** @brief Converts the path to UTF-8 and folds ASCII uppercase letters.
	 * @param Path Filesystem path supplied as path for the path name.
	 * @return U 8 string result for lowercase name.
	 */
	static std::u8string LowercaseName(const fs::path& Path);
};
} // namespace Mod::Tools
