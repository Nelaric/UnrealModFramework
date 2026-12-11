// Copyright (c) 2026 Nelaric Contributors
/** @file GenerationPaths.h
 * @brief Resolves artifact and input paths within the generation layout.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Generation/GenerationInput.h"

#include <string>

namespace Mod::HeaderTool
{
/// Resolves artifact and input paths within the generation layout.
class GenerationPaths
{
public:
	/** @brief Rewrites known source roots in input strings for stable manifests.
	 * @param Input Generation input supplied to the generation paths.
	 * @param Text Text supplied for the current operation.
	 * @return Text result for normalize input.
	 */
	static std::string NormalizeInput(const GenerationInput& Input, std::string Text);
};
} // namespace Mod::HeaderTool
