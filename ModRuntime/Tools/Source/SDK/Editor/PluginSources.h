// Copyright (c) 2026 Nelaric Contributors
/** @file PluginSources.h */
#pragma once

#include "SDK/Packaging/SDKRequest.h"

#include <filesystem>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;

class PluginSources
{
public:
	static constexpr char DevelopmentPluginName[] = "ModDevelopmentSDKEditor";
	static constexpr char DevelopmentModuleName[] = "DevelopmentEditor";

	/// Renders the UE plugin source for the selected SDK use case.
	static void PrepareSDKSource(const SDKRequest& Request, const fs::path& Source, bool bGameHost = false);
	/// Stages the embedded Editor plugin and returns its descriptor path.
	static fs::path PrepareDevelopmentSource(const fs::path& Source);
};
} // namespace Mod::SDKTool
