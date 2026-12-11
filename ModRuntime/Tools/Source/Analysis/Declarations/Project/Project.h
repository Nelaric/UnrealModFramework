// Copyright (c) 2026 Nelaric Contributors
/** @file Project.h
 * @brief Identifies the Unreal project selected for declaration analysis.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include <filesystem>
#include <vector>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

/// A project and its resolved, existing source scan directories.
struct Project
{
	/// Canonical project descriptor path.
	fs::path File;
	/// Directory containing the project descriptor.
	fs::path Root;
	/// Existing, canonical scan roots.
	std::vector<fs::path> Directories;
};
} // namespace Mod::HeaderTool
