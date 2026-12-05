// Copyright (c) 2026 Nelaric Contributors
/** @file BundleAssembly.h */
#pragma once

#include "ModSDKTool/src/Build/SDKRequest.h"
#include "ModSDKTool/src/Editor/PluginPackages.h"

#include <filesystem>
#include <nlohmann/json.hpp>
#include <string>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

class BundleAssembly
{
public:
	static void CopySDKPackages(const SDKRequest& Request, const PluginPackages& Packages, const std::string& Plugin,
	                            const fs::path& Bundle);
	static void CopySDKNativeArtifacts(const SDKRequest& Request, const fs::path& Bundle);
	static Json WriteBundleManifest(const SDKRequest& Request, const fs::path& Bundle, const std::string& Plugin,
	                                const Json& GameVerification);
};
} // namespace Mod::SDKTool
