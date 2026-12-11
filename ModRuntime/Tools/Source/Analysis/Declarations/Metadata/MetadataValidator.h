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
/** @brief Validates parsed fields, adds defaults, and returns located diagnostics.
 * @param Macro Export invocation whose metadata fields are validated and updated.
 * @param Options Project option choices, or null to skip choice lookup.
 * @param Source Source buffer that contains the invocation.
 * @return Located diagnostics, or an empty vector if validation succeeded.
 */
std::vector<std::string> ValidateMetadata(ExportMacro& Macro, const MetadataOptions* Options,
                                          const std::string& Source);
} // namespace Mod::HeaderTool
