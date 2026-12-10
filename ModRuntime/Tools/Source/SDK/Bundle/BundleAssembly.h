// Copyright (c) 2026 Nelaric Contributors
/** @file BundleAssembly.h */
#pragma once

#include "SDK/Packaging/SDKRequest.h"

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
	/// Populates a staged bundle with validated data and generated files.
	static void WriteSDKArtifacts(const SDKRequest& Request, const fs::path& Bundle);
	/**
	 * @brief Inventories the artifacts and commits the bundle's manifest.
	 * @param BeforePublish Optional check called before writing the manifest.
	 */
	static Json WriteBundleManifest(const SDKRequest& Request, const fs::path& Bundle, const std::string& Plugin,
	                                const Json& GameVerification, const std::function<void()>& BeforePublish);
};
} // namespace Mod::SDKTool
