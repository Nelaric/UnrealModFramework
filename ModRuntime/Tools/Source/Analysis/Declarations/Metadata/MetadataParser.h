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
/// Parses the metadata attached to a native export marker.
class MetadataParser
{
public:
	/** @brief Parses named literal arguments and reports physical source
	 * locations.
	 * @param Macro Macro supplied for the current operation.
	 * @param Source Source supplied for the current operation.
	 * @return The metadata selected for declaration metadata validation.
	 */
	static std::vector<MetadataField> ParseMetadata(const ExportMacro& Macro, const std::string& Source);
};
} // namespace Mod::HeaderTool
