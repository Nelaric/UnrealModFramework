// Copyright (c) 2026 Nelaric Contributors
/** @file MacroScanner.h */
#pragma once

#include "Analysis/Declarations/Scan/ExportMacro.h"

#include <filesystem>
#include <string>
#include <vector>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

class MacroScanner
{
public:
	/// Reads a source file and applies ScanSource to its exact bytes.
	static std::vector<ExportMacro> ScanFile(const fs::path& Path);
	/** @brief Collects lexical export invocations in physical source order.
	 * @details Omits arms excluded by simple WITH_EDITOR guards. Other
	 * conditional expressions stay unresolved until target AST analysis.
	 * @throws std::runtime_error for malformed input such as an unclosed
	 * export invocation.
	 */
	static std::vector<ExportMacro> ScanSource(const fs::path& Path, const std::string& Source);
};
} // namespace Mod::HeaderTool
