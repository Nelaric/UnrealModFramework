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
	/// Verifies an existing bundle's complete declared file inventory.
	static Json InspectSDK(const fs::path& Directory);
	/// Finds the contract in current bundles and bundles published before the naming change.
	static fs::path ContractFile(const fs::path& Directory);
};
} // namespace Mod::SDKTool
