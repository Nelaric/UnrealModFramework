// Copyright (c) 2026 Nelaric Contributors
/** @file File.h
 * @brief Provides host file operations used by the build tools.
 * @details Part of ModTool's platform adapters.
 */
#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace Mod::BuildTool
{
namespace fs = std::filesystem;

/// Provides host file operations used by the build tools.
class File
{
public:
	/** @brief Reads a regular file as bytes and reports I/O failures.
	 * @param Path Filesystem path supplied as path for the file.
	 * @return Text result for file.
	 */
	static std::string ReadFile(const fs::path& Path);
	/** @brief Writes through a sibling temporary file and replaces the
	 * destination.
	 * @param Path Filesystem path supplied as path for the file.
	 * @param Contents Contents supplied for the current operation.
	 */
	static void WriteFileAtomically(const fs::path& Path, std::string_view Contents);
	/** @brief Atomically replaces a file on the same filesystem.
	 * @param Source Filesystem path supplied as source for the file.
	 * @param Destination Destination supplied for the current operation.
	 */
	static void ReplaceFileAtomically(const fs::path& Source, const fs::path& Destination);
};
} // namespace Mod::BuildTool
