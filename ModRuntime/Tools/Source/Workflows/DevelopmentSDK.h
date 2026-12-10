// Copyright (c) 2026 Nelaric Contributors
/** @file DevelopmentSDK.h
 * @brief Coordinates the multi-step development SDK workflow.
 * @details Part of ModTool's development workflows.
 */
#pragma once

#include <filesystem>
#include <nlohmann/json.hpp>

namespace Mod::SDKTool
{
/// Coordinates artifact preparation, verification and SDK publication.
class DevelopmentSDK
{
public:
	/** @brief Publishes a versioned SDK from existing target generations.
	 * @param Directory Root containing the existing generation records.
	 * @return A JSON summary identifying the published bundle.
	 */
	static nlohmann::json BuildExisting(const std::filesystem::path& Directory);
	/** @brief Publishes the SDK for a verified interactive Editor task.
	 * @param TaskFile BuildingSDK task record with its verified profile.
	 * @return The publisher's JSON result with the originating task ID.
	 * @details The task may be claimed only once. Publish the result record
	 * after the contract and bundle workflow succeeds.
	 */
	static nlohmann::json BuildFromEditor(const std::filesystem::path& TaskFile);
	/** @brief Builds and verifies the standalone integration SDK.
	 * @param Project Host Unreal project descriptor.
	 * @param Engine Engine installation used for target generation.
	 * @return A JSON result for the verified bundle.
	 * @details Holds project and build locks through publication.
	 */
	static nlohmann::json Build(const std::filesystem::path& Project, const std::filesystem::path& Engine);
	/** @brief Publishes the copy-ready plugin for the author Editor.
	 * @param Project Built host project providing the published exports.
	 * @param Engine Engine installation matching the host and author target.
	 * @return JSON describing the published author plugin.
	 * @details Derives contracts from the existing Editor build and writes
	 * the result only after the author plugin is available.
	 */
	static nlohmann::json BuildAuthor(const std::filesystem::path& Project, const std::filesystem::path& Engine);
};
} // namespace Mod::SDKTool
