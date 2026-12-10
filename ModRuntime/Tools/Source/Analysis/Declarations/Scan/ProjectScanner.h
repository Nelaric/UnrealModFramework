// Copyright (c) 2026 Nelaric Contributors
/** @file ProjectScanner.h */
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
	ProjectScanner(const fs::path& Input, const fs::path& OptionsFile);
	/// Consumes the scanner and returns declarations and their diagnostics.
	ScanResult Run() &&;

private:
	void LoadOptions();
	void ScanFile(const fs::path& SourceFile);
	void ValidateExport(ExportMacro& Macro, const std::string& Source);

	ScanResult Result;
	fs::path CatalogPath;
	std::optional<MetadataOptions> Options;
	bool bAttemptedOptions = false;
};
} // namespace Mod::HeaderTool
