// Copyright (c) 2026 Nelaric Contributors
/** @file ResponseFile.h
 * @brief Reads and writes compiler response files.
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

/// Loads and writes compiler response files.
class ResponseFile
{
public:
	/** @brief Atomically writes arguments in the requested response dialect.
	 * @param Format msvc or gnu.
	 * @details Writes UTF-16LE with BOM for MSVC on Windows, keeping separate
	 * option values on one line. GNU quotes and escapes each argument on its
	 * own line.
	 * @param Path Filesystem path supplied as path for the response file.
	 * @param Arguments Arguments supplied to the selected tool or process.
	 */
	static void WriteResponseFile(const fs::path& Path, const std::vector<std::string>& Arguments,
	                              std::string_view Format);
};
} // namespace Mod::BuildTool
