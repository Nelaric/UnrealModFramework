// Copyright (c) 2026 Nelaric Contributors
/** @file WatchedFiles.h */
#pragma once

#include <filesystem>
#include <vector>

namespace Mod::Tools
{
namespace fs = std::filesystem;

/// Selects source and configuration inputs that invalidate generated files.
class WatchedFiles
{
public:
	static bool IsSourceFile(const fs::path& Path);
	static bool IsExcludedDirectory(const fs::path& Path);

	static std::vector<fs::path> CollectSourceFiles(std::vector<fs::path> Pending);

	static std::vector<fs::path> CollectConfigFiles(const fs::path& Root);
};
} // namespace Mod::Tools
