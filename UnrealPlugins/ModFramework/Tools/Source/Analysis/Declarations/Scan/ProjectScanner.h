// Copyright (c) 2026 Nelaric Contributors
/** @file ProjectScanner.h
 * @brief Scans the selected project for supported declarations.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Metadata/MetadataOptions.h"
#include "Analysis/Declarations/Scan/ExportMacro.h"
#include "Analysis/Declarations/Scan/ScanResult.h"

#include <filesystem>
#include <optional>
#include <string>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

/// Collects project and plugin export markers with located diagnostics.
class ProjectScanner
{
public:
	/** @brief Initializes a project scanner for the lexical export scan.
	 * @param Input Path supplied to the project scanner.
	 * @param OptionsFile Location used for the options.
	 */
	ProjectScanner(const fs::path& Input, const fs::path& OptionsFile);
	/** @brief Consumes the scanner and returns declarations and their diagnostics.
	 * @return Scan result result for run.
	 */
	ScanResult Run() &&;

private:
	/// Loads the options used by the project scanner.
	void LoadOptions();
	/** @brief Scans the file for the project scanner.
	 * @param SourceFile Location used for the source.
	 */
	void ScanFile(const fs::path& SourceFile);
	/** @brief Validates the export for the project scanner.
	 * @param Macro Macro supplied for the current operation.
	 * @param Source Source supplied for the current operation.
	 */
	void ValidateExport(ExportMacro& Macro, const std::string& Source);

	/// Stores the scan result used by the project scanner.
	ScanResult Result;
	/// Filesystem location for catalog used by the project scanner.
	fs::path CatalogPath;
	/// Records the options selected for the project scanner.
	std::optional<MetadataOptions> Options;
	/// Flag consulted when handling attempted options in the project scanner.
	bool bAttemptedOptions = false;
};
} // namespace Mod::HeaderTool
