// Copyright (c) 2026 Nelaric Contributors
/** @file SDKBundle.h */
#pragma once

#include <filesystem>
#include <nlohmann/json.hpp>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

class SDKBundle
{
public:
	/// Reports the publication identity and capabilities in the bundle manifest.
	static Json InspectSDK(const fs::path& Directory);
	/// Prefers SDKContract.json and falls back to the legacy SdkContract.json.
	static fs::path ContractFile(const fs::path& Directory);
};
} // namespace Mod::SDKTool
