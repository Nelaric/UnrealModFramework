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
	/// Finds the contract in current bundles and bundles published before the naming change.
	static fs::path ContractFile(const fs::path& Directory);
};
} // namespace Mod::SDKTool
