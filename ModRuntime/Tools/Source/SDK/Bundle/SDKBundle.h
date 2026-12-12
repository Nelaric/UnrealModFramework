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
	/** @brief Validates the portable content resource in an SDK.
	 * @param Directory Bundle root or staged versioned release.
	 * @param Manifest Source SDK manifest describing the expected layout.
	 * @validation Checks the declared resource against the inventory and
	 * delegates byte and host identity checks to SDKInputs::ReadHostContent.
	 * @throws std::exception on missing or inconsistent content artifacts.
	 */
	static void VerifyHostContent(const fs::path& Directory, const Json& Manifest);

	/** @brief Reports the publication identity and capabilities in the bundle
	 * manifest.
	 * @param Directory Directory used to resolve the paths for this operation.
	 * @return JSON result for inspect SDK.
	 */
	static Json InspectSDK(const fs::path& Directory);
};
} // namespace Mod::SDKTool
