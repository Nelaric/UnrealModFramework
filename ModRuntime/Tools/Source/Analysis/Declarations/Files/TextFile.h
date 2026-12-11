// Copyright (c) 2026 Nelaric Contributors
/** @file TextFile.h
 * @brief Reads the text inputs consumed by declaration analysis.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include <filesystem>
#include <string>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

/// Loads the text inputs consumed by declaration analysis.
class TextFile
{
public:
	/** @brief Reads a file without changing its byte offsets or line endings.
	 * @param Path Filesystem path supplied as path for the text file.
	 * @return Text result for text file.
	 */
	static std::string ReadTextFile(const fs::path& Path);
};
} // namespace Mod::HeaderTool
