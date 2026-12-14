// Copyright (c) 2026 Nelaric Contributors
/** @file EditorSDKPaths.h
 * @brief Resolves common paths in the staged Editor SDK layout.
 * @details Part of ModTool's shared native utilities.
 */
#pragma once

#include <filesystem>

/// Defines shared paths inside the staged author Editor SDK.
namespace Mod::Tools::EditorSDKPaths
{
namespace fs = std::filesystem;

/** @brief Locates the working directory for Editor SDK tasks.
 * @param Project Project descriptor for the active Editor.
 * @return Absolute when the project descriptor is absolute.
 */
inline fs::path StateDirectory(const fs::path& Project)
{
	return Project.parent_path() / "Intermediate/ModTools/DevelopmentSDK";
}

/** @brief Locates the publication directory for the project's SDK.
 * @param Project Project descriptor for the active Editor.
 * @return Absolute when the project descriptor is absolute.
 */
inline fs::path OutputDirectory(const fs::path& Project)
{
	return Project.parent_path() / "Saved/ModTools/DevelopmentSDK";
}
} // namespace Mod::Tools::EditorSDKPaths
