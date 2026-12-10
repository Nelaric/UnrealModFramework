// Copyright (c) 2026 Nelaric Contributors
/** @file ArtifactRenderer.h */
#pragma once

#include "Analysis/Declarations/Generation/Artifacts/GeneratedBatch.h"
#include "Analysis/Declarations/Generation/GenerationModel.h"

namespace Mod::HeaderTool
{
class ArtifactRenderer
{
public:
	/// Renders the contract, host glue and native SDK artifacts in memory.
	static GeneratedBatch RenderArtifacts(GenerationModel& Model);
};
} // namespace Mod::HeaderTool
