// Copyright (c) 2026 Nelaric Contributors
/** @file SourceReport.h
 * @brief Summarizes declaration results from a parsed source input.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Host/Files/TemporaryName.h"

#include <filesystem>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

/// Owns the temporary request and report used by Hook source analysis.
struct SourceReport
{
	/** @brief Initializes a source report for libclang declaration analysis.
	 * @param Directory Directory used to resolve the paths for this operation.
	 */
	explicit SourceReport(const fs::path& Directory)
	    : File(Directory / ("umf-mht-source-" + Mod::BuildTool::TemporaryName::UniqueSuffix() + ".json")),
	      Request(fs::path(File).replace_extension(".request.json"))
	{
	}

	/// Filesystem location for file used by the source report.
	const fs::path File;
	/// Filesystem location for request used by the source report.
	const fs::path Request;

	/// Releases resources owned by the source report.
	~SourceReport();
};
} // namespace Mod::HeaderTool
