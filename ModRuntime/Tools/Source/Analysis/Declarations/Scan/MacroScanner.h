// Copyright (c) 2026 Nelaric Contributors
/** @file MacroScanner.h
 * @brief Discovers export marker invocations in C++ sources.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Scan/ExportMacro.h"

#include <filesystem>
#include <string>
#include <vector>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

/// Discovers export marker invocations in C++ sources.
class MacroScanner
{
public:
	/** @brief Reads a source file and applies ScanSource to its exact bytes.
	 * @param Path Filesystem path supplied as path for the macro scanner.
	 * @return The scan file selected for the lexical export scan.
	 */
	static std::vector<ExportMacro> ScanFile(const fs::path& Path);
	/** @brief Collects lexical export invocations in physical source order.
	 * @details Omits arms excluded by simple WITH_EDITOR guards. Other
	 * conditional expressions stay unresolved until target AST analysis.
	 * @throws std::runtime_error for malformed input such as an unclosed
	 * export invocation.
	 * @param Path Filesystem path supplied as path for the macro scanner.
	 * @param Source Source supplied for the current operation.
	 * @return The scan source selected for the lexical export scan.
	 */
	static std::vector<ExportMacro> ScanSource(const fs::path& Path, const std::string& Source);
};
} // namespace Mod::HeaderTool
