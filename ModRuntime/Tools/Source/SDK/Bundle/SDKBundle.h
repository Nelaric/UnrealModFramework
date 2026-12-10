// Copyright (c) 2026 Nelaric Contributors
/** @file SDKBundle.h
 * @brief Coordinates assembly and publication of the author SDK bundle.
 * @details Part of ModTool's SDK generation and packaging.
 */
#pragma once

#include <filesystem>
#include <nlohmann/json.hpp>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

/// Coordinates assembly and publication of the author SDK bundle.
class SDKBundle
{
public:
	/** @brief Reports the publication identity and capabilities in the bundle
	 * manifest.
	 * @param Directory Directory used to resolve the paths for this operation.
	 * @return JSON result for inspect SDK.
	 */
	static Json InspectSDK(const fs::path& Directory);
	/** @brief Prefers SDKContract.json and falls back to the legacy
	 * SdkContract.json.
	 * @param Directory Directory used to resolve the paths for this operation.
	 * @return Path to the contract file.
	 */
	static fs::path ContractFile(const fs::path& Directory);
};
} // namespace Mod::SDKTool
