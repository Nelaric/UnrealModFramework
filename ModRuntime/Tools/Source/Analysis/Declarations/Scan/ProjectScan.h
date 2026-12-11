// Copyright (c) 2026 Nelaric Contributors
/** @file ProjectScan.h
 * @brief Carries scanned export declarations for one project.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Scan/ScanResult.h"

#include <filesystem>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

/// Carries scanned export declarations for one project.
class ProjectScan
{
public:
	/** @brief Scans the project and discovered plugins for export macros.
	 * @param Input Project descriptor or project directory to scan.
	 * @param Options Explicit option snapshot when it names a file.
	 * @return Invocations and file-local diagnostics. A report containing
	 * diagnostics is unsuitable as evidence of a successful scan.
	 */
	static ScanResult ScanProject(const fs::path& Input, const fs::path& Options);
};
} // namespace Mod::HeaderTool
