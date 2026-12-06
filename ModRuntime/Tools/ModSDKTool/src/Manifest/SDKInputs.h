// Copyright (c) 2026 Nelaric Contributors
/** @file SDKInputs.h */
#pragma once

#include "ModSDKTool/src/Build/SDKRequest.h"

#include <filesystem>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;

class SDKInputs
{
public:
	static void AddInput(SDKRequest& Request, const fs::path& File);

	/// Freezes the public artifacts consumed by this build.
	static void SnapshotArtifacts(SDKRequest& Request, const fs::path& Directory);
};
} // namespace Mod::SDKTool
