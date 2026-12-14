// Copyright (c) 2026 Nelaric Contributors
/** @file DiagnosticLocation.h
 * @brief Formats locations for source-aware generation diagnostics.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include <cstddef>
#include <filesystem>
#include <string>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

/// Formats locations for source-aware generation diagnostics.
class DiagnosticLocation
{
public:
	/** @brief Formats a filesystem path in double quotes for diagnostic output.
	 * @param Path Filesystem path supplied as path for the diagnostic location.
	 * @return Text result for quote diagnostic path.
	 */
	static std::string QuoteDiagnosticPath(const fs::path& Path);
	/** @brief Formats a diagnostic path followed by its one-based source
	 * coordinates.
	 * @param Path Filesystem path supplied as path for the diagnostic location.
	 * @param Line Line supplied for the current operation.
	 * @param Column Column supplied for the current operation.
	 * @return Text result for format diagnostic location.
	 */
	static std::string FormatDiagnosticLocation(const fs::path& Path, std::size_t Line, std::size_t Column);
};
} // namespace Mod::HeaderTool
