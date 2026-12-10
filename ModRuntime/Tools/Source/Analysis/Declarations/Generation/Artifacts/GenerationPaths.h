// Copyright (c) 2026 Nelaric Contributors
/** @file GenerationPaths.h */
#pragma once

#include "Analysis/Declarations/Generation/GenerationInput.h"

#include <string>

namespace Mod::HeaderTool
{
class GenerationPaths
{
public:
	/// Rewrites known source roots in input strings for stable manifests.
	static std::string NormalizeInput(const GenerationInput& Input, std::string Text);
};
} // namespace Mod::HeaderTool
