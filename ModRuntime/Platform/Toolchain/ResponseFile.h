// Copyright (c) 2026 Nelaric Contributors
/** @file ResponseFile.h */
#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace Mod::BuildTool
{
namespace fs = std::filesystem;

class ResponseFile
{
public:
	/** @brief Atomically writes arguments in the requested response dialect.
	 * @param Format msvc or gnu.
	 * @details Writes UTF-16LE with BOM for MSVC on Windows, keeping separate
	 * option values on one line. GNU quotes and escapes each argument on its
	 * own line.
	 */
	static void WriteResponseFile(const fs::path& Path, const std::vector<std::string>& Arguments,
	                              std::string_view Format);
};
} // namespace Mod::BuildTool
