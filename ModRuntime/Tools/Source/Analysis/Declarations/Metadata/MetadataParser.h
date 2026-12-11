// Copyright (c) 2026 Nelaric Contributors
/** @file MetadataParser.h
 * @brief Parses the metadata attached to a native export marker.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Metadata/MetadataField.h"
#include "Analysis/Declarations/Scan/ExportMacro.h"

#include <string>
#include <vector>

namespace Mod::HeaderTool
{
/** @brief Parses named literal arguments and reports physical source locations.
 * @param Macro Export invocation whose metadata arguments are parsed.
 * @param Source Source buffer that contains the invocation.
 * @return Parsed metadata fields for declaration analysis.
 */
std::vector<MetadataField> ParseMetadata(const ExportMacro& Macro, const std::string& Source);
} // namespace Mod::HeaderTool
