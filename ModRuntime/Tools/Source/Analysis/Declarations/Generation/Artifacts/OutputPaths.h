// Copyright (c) 2026 Nelaric Contributors
/** @file OutputPaths.h
 * @brief Builds paths for a generated host target's outputs.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include <filesystem>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

/// Builds paths for a generated host target's outputs.
class OutputPaths
{
public:
	/** @brief Handles canonical file system path for the output paths.
	 * @param File Filesystem path supplied as file for the output paths.
	 * @return Path to the canonical file system path.
	 */
	static fs::path CanonicalFileSystemPath(const fs::path& File);
	/** @brief Resolves an artifact name within the owned generation directory.
	 * @param Root Filesystem directory supplied as root for the output paths.
	 * @param Relative Relative supplied for the current operation.
	 * @return Path to the checked path.
	 */
	static fs::path CheckedPath(const fs::path& Root, const fs::path& Relative);

	/** @brief Handles same part for the output paths.
	 * @param Left Left operand of the comparison or composition.
	 * @param Right Right operand of the comparison or composition.
	 * @return Whether the output paths accepted the requested operation.
	 */
	static bool SamePart(const fs::path& Left, const fs::path& Right);
};
} // namespace Mod::HeaderTool
