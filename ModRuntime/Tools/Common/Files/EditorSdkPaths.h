// Copyright (c) 2026 Nelaric Contributors
/** @file EditorSdkPaths.h */
#pragma once

#include <filesystem>

namespace Mod::Tools::EditorSdkPaths
{
namespace fs = std::filesystem;

inline fs::path StateDirectory(const fs::path& Project)
{
	return Project.parent_path() / "Intermediate/ModTools/DevelopmentKit";
}

inline fs::path OutputDirectory(const fs::path& Project)
{
	return Project.parent_path() / "Saved/ModTools/DevelopmentKit";
}
} // namespace Mod::Tools::EditorSdkPaths
