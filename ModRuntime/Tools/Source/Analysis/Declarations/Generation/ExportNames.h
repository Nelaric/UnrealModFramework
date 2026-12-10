// Copyright (c) 2026 Nelaric Contributors
/** @file ExportNames.h */
#pragma once

#include "Analysis/Declarations/Generation/GenerationModel.h"
#include "Analysis/Declarations/Metadata/MetadataOptions.h"

namespace Mod::HeaderTool
{
class ExportNames
{
public:
	/// Assigns public names and compatible redirect aliases to the model.
	static void AssignExportNames(GenerationModel& Model, const MetadataOptions& Options);
};
} // namespace Mod::HeaderTool
