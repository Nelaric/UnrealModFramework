// Copyright (c) 2026 Nelaric Contributors
/** @file Path.h */
#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace Mod::BuildTool
{
namespace fs = std::filesystem;

class Path
{
public:
	struct Less
	{
		bool operator()(const fs::path& Left, const fs::path& Right) const;
	};

	/// Compares normalized paths with the native host's comparison rules.
	static bool SamePath(const fs::path& Left, const fs::path& Right);
	/** @brief Tests containment of lexically normalized path components.
	 * @param Child Candidate path to test.
	 * @param Root Root for the comparison.
	 * @return Whether Child is under Root.
	 * @details Resolve paths first when filesystem links affect containment.
	 */
	static bool IsInside(const fs::path& Child, const fs::path& Root);
	/// Detects directory symlinks and Windows junctions before a directory walk.
	static bool IsDirectoryLink(const fs::path& Directory);
	/// Builds an absolute path key using native case comparison rules.
	static std::string ComparisonKey(const fs::path& File);
	/// Converts a native path to UTF-8.
	static std::string PathToUtf8(const fs::path& Path);
	/// Converts UTF-8 to a native path.
	static fs::path PathFromUtf8(std::string_view Text);
	/// Prepares a path for file I/O, including Windows long paths.
	static fs::path FileSystemPath(const fs::path& Path);
	/// Resolves a path relative to an explicit input directory.
	static fs::path ResolvePath(const fs::path& Base, std::string_view Text);
	/// Requires a generated file to remain inside its declared root.
	static fs::path ResolveGeneratedPath(const fs::path& Root, std::string_view Text);
};
} // namespace Mod::BuildTool
