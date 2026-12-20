// Copyright (c) 2026 Nelaric Contributors
/** @file ReleaseSDK.h
 * @brief Coordinates publication of an author SDK release.
 * @details Part of ModTool's SDK generation and packaging.
 */
#pragma once

#include <filesystem>
#include <nlohmann/json.hpp>

namespace Mod::SDKTool
{
/// Publishes the release inputs used to cook DLC against a staged Game.
class ReleaseSDK
{
public:
	/** @brief Publishes DLC cook inputs and installs the metadata beside a staged
	 * Game.
	 * @param Bundle Bundle supplied for the current operation.
	 * @param Link Host link receipt with content and API witnesses.
	 * @param Registry Registry supplied for the current operation.
	 * @param StagedProject Staged project supplied for the current operation.
	 * @param Support Support supplied for the current operation.
	 * @param Output Destination for the path.
	 * @return Release metadata and the installed SDK and sidecar paths.
	 * @throws std::runtime_error If the build, SDK and stage disagree on
	 * the target, image, bindings or content identity. Verification runs
	 * before the release metadata is installed.
	 */
	static nlohmann::json Publish(const std::filesystem::path& Bundle, const std::filesystem::path& Link,
	                              const std::filesystem::path& Registry, const std::filesystem::path& StagedProject,
	                              const std::filesystem::path& Support, const std::filesystem::path& Output);
};
} // namespace Mod::SDKTool
