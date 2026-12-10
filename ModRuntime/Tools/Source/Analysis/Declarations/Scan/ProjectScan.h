// Copyright (c) 2026 Nelaric Contributors
/** @file ProjectScan.h */
#pragma once

#include "Analysis/Declarations/Scan/ScanResult.h"

#include <filesystem>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

class ProjectScan
{
public:
	/** @brief Scans the project and discovered plugins for export macros.
	 * @param OptionsFile Explicit option snapshot when it names a file.
	 * @return Invocations and file-local diagnostics. A report containing
	 * diagnostics is unsuitable as evidence of a successful scan.
	 */
	static ScanResult ScanProject(const fs::path& Input, const fs::path& Options);
};
} // namespace Mod::HeaderTool
