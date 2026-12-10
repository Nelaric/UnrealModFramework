// Copyright (c) 2026 Nelaric Contributors
/** @file ScanReport.h
 * @brief Formats the lexical export scan as structured results.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Scan/ScanResult.h"

namespace Mod::HeaderTool
{
/// Formats the lexical export scan as structured results.
class ScanReport
{
public:
	/** @brief Writes the JSON scan report to stdout.
	 * @param Result Result record associated with the operation.
	 */
	static void WriteScanReport(const ScanResult& Result);
};
} // namespace Mod::HeaderTool
