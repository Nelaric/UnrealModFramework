// Copyright (c) 2026 Nelaric Contributors
/** @file ProjectSources.h
 * @brief Discovers the project files that declaration scanning can inspect.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Project/Project.h"

#include <filesystem>
#include <vector>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

/// Discovers the project files that declaration scanning can inspect.
class ProjectSources
{
public:
	/** @brief Collects source files once each, following links without revisiting
	 * dirs.
	 * @param Project Unreal project used as the input scope for the operation.
	 * @return The source files selected for ModTool's declaration analysis.
	 */
	static std::vector<fs::path> CollectSourceFiles(const Project& Project);
};
} // namespace Mod::HeaderTool
