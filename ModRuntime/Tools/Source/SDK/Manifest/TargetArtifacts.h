// Copyright (c) 2026 Nelaric Contributors
/** @file TargetArtifacts.h
 * @brief Validates target artifacts used to generate an SDK.
 * @details Part of ModTool's SDK generation and packaging.
 */
#pragma once

#include "SDK/Packaging/SDKRequest.h"

namespace Mod::SDKTool
{
/// Validates target artifacts used to generate an SDK.
class TargetArtifacts
{
public:
	/** @brief Validates target generations and collects shared Runtime inputs.
	 * @details Manifests must describe complete flat generations with the
	 * requested purpose, unique target profiles and a matching contract.
	 * @param Request Inputs already selected for this operation.
	 */
	static void ReadTargets(SDKRequest& Request);
};
} // namespace Mod::SDKTool
