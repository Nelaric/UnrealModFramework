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
	/** @brief Renders host and SDK artifacts for one target.
	 * @param Model Supplies declarations and optional host catalogs.
	 * @validation HostContentDigest checks supplied content metadata.
	 * @sideeffects Consumes the host snapshot and hook sources.
	 * @return Generated files and their public contract identities.
	 * @throws std::runtime_error For invalid or oversized content.
	 * @throws nlohmann::json::exception For malformed metadata.
	 */
	static GeneratedBatch RenderArtifacts(GenerationModel& Model);
};
} // namespace Mod::HeaderTool
