// Copyright (c) 2026 Nelaric Contributors
/** @file SDKInputs.h */
#pragma once

#include "SDK/Packaging/SDKRequest.h"

#include <filesystem>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;

class SDKInputs
{
public:
	/// Records the input file's canonical path and content digest.
	static void AddInput(SDKRequest& Request, const fs::path& File);

	/// Freezes the public artifacts consumed by this build.
	static void SnapshotArtifacts(SDKRequest& Request, const fs::path& Directory);
};
} // namespace Mod::SDKTool
