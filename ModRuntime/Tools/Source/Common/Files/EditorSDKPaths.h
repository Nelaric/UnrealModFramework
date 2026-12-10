// Copyright (c) 2026 Nelaric Contributors
/** @file EditorSDKPaths.h */
#pragma once

#include <filesystem>

namespace Mod::Tools::EditorSDKPaths
{
namespace fs = std::filesystem;

/// Returns the project-local directory for in-progress Editor SDK tasks.
inline fs::path StateDirectory(const fs::path& Project)
{
	return Project.parent_path() / "Intermediate/ModTools/DevelopmentSDK";
}

/// Returns the project-local root used for published Editor SDK bundles.
inline fs::path OutputDirectory(const fs::path& Project)
{
	return Project.parent_path() / "Saved/ModTools/DevelopmentSDK";
}

/// Returns the state path used by earlier Editor SDK tasks.
inline fs::path LegacyStateDirectory(const fs::path& Project)
{
	return Project.parent_path() / "Intermediate/ModTools/DevelopmentKit";
}

/// Returns the publication root used by earlier Editor SDK versions.
inline fs::path LegacyOutputDirectory(const fs::path& Project)
{
	return Project.parent_path() / "Saved/ModTools/DevelopmentKit";
}
} // namespace Mod::Tools::EditorSDKPaths
