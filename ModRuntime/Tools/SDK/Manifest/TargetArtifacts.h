// Copyright (c) 2026 Nelaric Contributors
/** @file TargetArtifacts.h */
#pragma once

#include "SDK/Packaging/SDKRequest.h"

namespace Mod::SDKTool
{
class TargetArtifacts
{
public:
	/// Validates per-target host bindings and collects the shared Runtime's inputs.
	static void ReadTargets(SDKRequest& Request);
};
} // namespace Mod::SDKTool
