// Copyright (c) 2026 Nelaric Contributors
/** @file UEProjectBuild.h
 * @brief Drives the Unreal project build required by host workflows.
 * @details Part of ModTool's host build tools.
 */
#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <nlohmann/json.hpp>

namespace Mod::BuildTool
{
struct UEHookTarget;

/// Builds project targets and prepares the host for SDK verification.
class UEProjectBuild
{
public:
	/** @brief Prepares local metadata and builds a specific project target through
	 * MBT.
	 * @param Target Target supplied for the current operation.
	 */
	static void Build(UEHookTarget Target);
	/** @brief Selects Preferred if it has the requested UBT target type.
	 * @return The sole target of that type if Preferred does not match.
	 * @throws std::runtime_error if the fallback is missing or ambiguous.
	 * @param Types Types supplied for the current operation.
	 * @param Type Text supplied to the Unreal project build.
	 * @param Preferred Preferred supplied for the current operation.
	 */
	static std::string ChooseTarget(const nlohmann::json& Types, std::string_view Type, const std::string& Preferred);
	/** @brief Builds from an isolated snapshot of the host project.
	 * @pre The workspace is outside the source project and engine.
	 * @details Without SDKPlugin, builds the Editor and Game. With an SDK
	 * plugin, prepares Editor metadata and verifies its Runtime in the Game.
	 * @param Host Host supplied for the current operation.
	 * @param Workspace Workspace supplied for the current operation.
	 * @param SDKPlugin SDK plugin supplied for the current operation.
	 * @return JSON result for development.
	 */
	static nlohmann::json BuildDevelopment(UEHookTarget Host, const std::filesystem::path& Workspace,
	                                       const std::filesystem::path& SDKPlugin);
};
} // namespace Mod::BuildTool
