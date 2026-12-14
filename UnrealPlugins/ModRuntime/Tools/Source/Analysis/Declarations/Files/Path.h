// Copyright (c) 2026 Nelaric Contributors
/** @file Path.h
 * @brief Converts and normalizes paths used by declaration analysis.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

/// Converts and normalizes paths used by declaration analysis.
class Path
{
public:
	/** @brief Converts a filesystem path to UTF-8 with forward slashes.
	 * @param Path Filesystem path supplied as path for the path.
	 * @return Text result for path to UTF 8.
	 */
	static std::string PathToUtf8(const fs::path& Path);
	/** @brief Converts a UTF-8 command-line or JSON path to a native path.
	 * @param Text Text supplied for the current operation.
	 * @return Path to the path from UTF 8.
	 */
	static fs::path PathFromUtf8(std::string_view Text);
};
} // namespace Mod::HeaderTool
