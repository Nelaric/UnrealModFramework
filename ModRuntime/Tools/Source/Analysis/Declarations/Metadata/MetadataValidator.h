// Copyright (c) 2026 Nelaric Contributors
/** @file MetadataValidator.h
 * @brief Checks parsed declaration metadata against its schema.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Metadata/MetadataOptions.h"
#include "Analysis/Declarations/Scan/ExportMacro.h"

#include <string>
#include <vector>

namespace Mod::HeaderTool
{
/// Checks parsed declaration metadata against its schema.
class MetadataValidator
{
public:
	/** @brief Validates parsed fields, adds defaults, and returns located
	 * diagnostics.
	 * @param Macro Macro supplied for the current operation.
	 * @param Options Options controlling the current operation.
	 * @param Source Source supplied for the current operation.
	 * @return The validate metadata selected for declaration metadata validation.
	 */
	static std::vector<std::string> ValidateMetadata(ExportMacro& Macro, const MetadataOptions* Options,
	                                                 const std::string& Source);
};
} // namespace Mod::HeaderTool
