// Copyright (c) 2026 Nelaric Contributors
/** @file ProjectReader.h
 * @brief Reads the project used as the source analysis root.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Project/Project.h"

#include <filesystem>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

/// Loads the project used as the source analysis root.
class ProjectReader
{
public:
	/** @brief Resolves a .uproject file or a directory containing exactly one.
	 * @param Input Path supplied to the project reader.
	 * @return Project result for load project.
	 */
	static Project LoadProject(const fs::path& Input);
};
} // namespace Mod::HeaderTool
