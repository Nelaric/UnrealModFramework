// Copyright (c) 2026 Nelaric Contributors
/** @file TargetArtifacts.h */
#pragma once

#include "SDK/Packaging/SDKRequest.h"

namespace Mod::SDKTool
{
class TargetArtifacts
{
public:
	/// Validates target host bindings and collects their Runtime inputs.
	static void ReadTargets(SDKRequest& Request);
};
} // namespace Mod::SDKTool
