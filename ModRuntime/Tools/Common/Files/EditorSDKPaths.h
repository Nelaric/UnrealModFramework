// Copyright (c) 2026 Nelaric Contributors
/** @file EditorSDKPaths.h */
#pragma once

#include <filesystem>

namespace Mod::Tools::EditorSDKPaths
{
namespace fs = std::filesystem;

inline fs::path StateDirectory(const fs::path& Project)
{
	return Project.parent_path() / "Intermediate/ModTools/DevelopmentSDK";
}

inline fs::path OutputDirectory(const fs::path& Project)
{
	return Project.parent_path() / "Saved/ModTools/DevelopmentSDK";
}

inline fs::path AuthorOutputDirectory(const fs::path& Project)
{
	return Project.parent_path() / "Saved/ModTools/AuthorSDK";
}

inline fs::path LegacyStateDirectory(const fs::path& Project)
{
	return Project.parent_path() / "Intermediate/ModTools/DevelopmentKit";
}

inline fs::path LegacyOutputDirectory(const fs::path& Project)
{
	return Project.parent_path() / "Saved/ModTools/DevelopmentKit";
}
} // namespace Mod::Tools::EditorSDKPaths
