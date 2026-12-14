// Copyright (c) 2026 Nelaric Contributors
/** @file ExportNames.h
 * @brief Computes the identifiers used by generated export bindings.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Generation/GenerationModel.h"
#include "Analysis/Declarations/Metadata/MetadataOptions.h"

namespace Mod::HeaderTool
{
/// Computes the identifiers used by generated export bindings.
class ExportNames
{
public:
	/** @brief Assigns public names and compatible redirect aliases to the model.
	 * @param Model Model supplied for the current operation.
	 * @param Options Options controlling the current operation.
	 */
	static void AssignExportNames(GenerationModel& Model, const MetadataOptions& Options);
};
} // namespace Mod::HeaderTool
