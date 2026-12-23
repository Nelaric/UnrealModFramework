// Copyright (c) 2026 Nelaric Contributors
/** @file Path.h
 * @brief Applies host-specific path comparison and normalization.
 * @details Part of ModTool's platform adapters.
 */
#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace Mod::BuildTool
{
namespace fs = std::filesystem;

/// Applies host-specific path comparison and normalization.
class Path
{
public:
	/// Provides less support for the native host tools.
	struct Less
	{
		/** @brief Applies the callable operation defined by the less.
		 * @param Left Left operand of the comparison or composition.
		 * @param Right Right operand of the comparison or composition.
		 * @return Whether the less accepted the requested operation.
		 */
		bool operator()(const fs::path& Left, const fs::path& Right) const;
	};

	/** @brief Compares normalized paths with the native host's comparison rules.
	 * @param Left Left operand of the comparison or composition.
	 * @param Right Right operand of the comparison or composition.
	 * @return Whether the path accepted the requested operation.
	 */
	static bool SamePath(const fs::path& Left, const fs::path& Right);
	/** @brief Tests containment of lexically normalized path components.
	 * @param Child Candidate path to test.
	 * @param Root Root for the comparison.
	 * @return Whether Child is under Root.
	 * @details Resolve paths first when filesystem links affect containment.
	 */
	static bool IsInside(const fs::path& Child, const fs::path& Root);
	/** @brief Detects directory symlinks and Windows junctions before a directory
	 * walk.
	 * @param Directory Directory used to resolve the paths for this operation.
	 * @return True when the directory link condition holds.
	 */
	static bool IsDirectoryLink(const fs::path& Directory);
	/** @brief Builds an absolute path key using native case comparison rules.
	 * @param File Filesystem path supplied as file for the path.
	 * @return Text result for comparison key.
	 */
	static std::string ComparisonKey(const fs::path& File);
	/** @brief Converts a native path to UTF-8.
	 * @param Path Filesystem path supplied as path for the path.
	 * @return Text result for path to UTF 8.
	 */
	static std::string PathToUtf8(const fs::path& Path);
	/** @brief Converts UTF-8 to a native path.
	 * @param Text Text supplied for the current operation.
	 * @return Path to the path from UTF 8.
	 */
	static fs::path PathFromUtf8(std::string_view Text);
	/** @brief Prepares a path for file I/O, including Windows long paths.
	 * @param Path Filesystem path supplied as path for the path.
	 * @return Path to the file system path.
	 */
	static fs::path FileSystemPath(const fs::path& Path);
	/** @brief Resolves existing path components while preserving a missing suffix.
	 * @param File Native input or output path, which may not exist yet.
	 * @return The normalized path with links in its existing prefix resolved.
	 * @throws std::filesystem::filesystem_error On a resolution error for
	 * an existing component.
	 */
	static fs::path WeaklyCanonical(const fs::path& File);
	/** @brief Resolves a path relative to an explicit input directory.
	 * @param Base Base used to resolve paths or positions for this operation.
	 * @param Text Text supplied for the current operation.
	 * @return Path to the path.
	 */
	static fs::path ResolvePath(const fs::path& Base, std::string_view Text);
	/** @brief Requires a generated file to remain inside its declared root.
	 * @param Root Filesystem directory supplied as root for the path.
	 * @param Text Text supplied for the current operation.
	 * @return Path to the generated path.
	 */
	static fs::path ResolveGeneratedPath(const fs::path& Root, std::string_view Text);
};
} // namespace Mod::BuildTool
