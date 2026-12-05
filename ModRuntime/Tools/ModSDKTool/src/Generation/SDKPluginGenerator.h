// Copyright (c) 2026 Nelaric Contributors
/** @file SDKPluginGenerator.h */
#pragma once

#include "ModSDKTool/src/Build/SDKRequest.h"

#include <filesystem>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;

class SDKPluginGenerator
{
public:
	/// Generates UE SDK source from supported, already resolved projections.
	static void GenerateSDKPlugin(const SDKRequest& Request, const fs::path& Directory, bool bGameHost);
};
} // namespace Mod::SDKTool
