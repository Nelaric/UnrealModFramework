// Copyright (c) 2026 Nelaric Contributors
/** @file OutputFiles.h
 * @brief Maps generated contents to their published output files.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include <filesystem>
#include <string>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

/// Maps generated contents to their published output files.
class OutputFiles
{
public:
	/** @brief Overwrites the staged file with exact bytes and reports write
	 * failure.
	 * @param File Filesystem path supplied as file for the output files.
	 * @param Bytes Byte contents consumed by the operation.
	 */
	static void Write(const fs::path& File, const std::string& Bytes);
};
} // namespace Mod::HeaderTool
