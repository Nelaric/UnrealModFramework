// Copyright (c) 2026 Nelaric Contributors
/** @file ArtifactRenderer.h
 * @brief Renders the generated sources and contract documents.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Generation/Artifacts/GeneratedBatch.h"
#include "Analysis/Declarations/Generation/GenerationModel.h"

namespace Mod::HeaderTool
{
/// Renders the generated sources and contract documents.
class ArtifactRenderer
{
public:
	/** @brief Renders the contract, host glue and native SDK artifacts in memory.
	 * @param Model Model supplied for the current operation.
	 * @return Generated batch result for render artifacts.
	 */
	static GeneratedBatch RenderArtifacts(GenerationModel& Model);
};
} // namespace Mod::HeaderTool
