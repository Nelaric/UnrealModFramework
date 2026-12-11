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

/** @brief Returns the project-local directory for in-progress Editor SDK
 * tasks.
 * @param Project Unreal project used as the input scope for the operation.
 * @return Path to the state directory.
 */
inline fs::path StateDirectory(const fs::path& Project)
{
	return Project.parent_path() / "Intermediate/ModTools/DevelopmentSDK";
}

/** @brief Returns the project-local root used for published Editor SDK
 * bundles.
 * @param Project Unreal project used as the input scope for the operation.
 * @return Path to the output directory.
 */
inline fs::path OutputDirectory(const fs::path& Project)
{
	return Project.parent_path() / "Saved/ModTools/DevelopmentSDK";
}

/** @brief Returns the state path used by earlier Editor SDK tasks.
 * @param Project Unreal project used as the input scope for the operation.
 * @return Path to the legacy state directory.
 */
inline fs::path LegacyStateDirectory(const fs::path& Project)
{
	return Project.parent_path() / "Intermediate/ModTools/DevelopmentKit";
}

/** @brief Returns the publication root used by earlier Editor SDK versions.
 * @param Project Unreal project used as the input scope for the operation.
 * @return Path to the legacy output directory.
 */
inline fs::path LegacyOutputDirectory(const fs::path& Project)
{
	return Project.parent_path() / "Saved/ModTools/DevelopmentKit";
}
} // namespace Mod::Tools::EditorSDKPaths
