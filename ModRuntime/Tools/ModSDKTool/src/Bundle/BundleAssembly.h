// Copyright (c) 2026 Nelaric Contributors
/** @file BundleAssembly.h */
#pragma once

#include "ModSDKTool/src/Build/SDKRequest.h"

#include <filesystem>
#include <functional>
#include <nlohmann/json.hpp>
#include <string>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

class BundleAssembly
{
public:
	static void WriteSDKArtifacts(const SDKRequest& Request, const fs::path& Bundle);
	static Json WriteBundleManifest(const SDKRequest& Request, const fs::path& Bundle, const std::string& Plugin,
	                                const Json& GameVerification, const std::function<void()>& BeforePublish);
};
} // namespace Mod::SDKTool
