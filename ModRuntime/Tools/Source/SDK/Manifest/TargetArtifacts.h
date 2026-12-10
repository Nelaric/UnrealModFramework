// Copyright (c) 2026 Nelaric Contributors
/** @file TargetArtifacts.h */
#pragma once

#include "SDK/Packaging/SDKRequest.h"

namespace Mod::SDKTool
{
class TargetArtifacts
{
public:
	/** @brief Validates target generations and collects shared Runtime inputs.
	 * @details Manifests must describe complete flat generations with the
	 * requested purpose, unique target profiles and a matching contract.
	 */
	static void ReadTargets(SDKRequest& Request);
};
} // namespace Mod::SDKTool
