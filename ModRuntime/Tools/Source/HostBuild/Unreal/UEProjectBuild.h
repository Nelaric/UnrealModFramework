// Copyright (c) 2026 Nelaric Contributors
/** @file UEProjectBuild.h */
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
	/// Prepares local metadata and builds a specific project target through MBT.
	static void Build(UEHookTarget Target);
	/** @brief Selects Preferred if it has the requested UBT target type.
	 * @return The sole target of that type if Preferred does not match.
	 * @throws std::runtime_error if the fallback is missing or ambiguous.
	 */
	static std::string ChooseTarget(const nlohmann::json& Types, std::string_view Type, const std::string& Preferred);
	/** @brief Builds from an isolated snapshot of the host project.
	 * @pre The workspace is outside the source project and engine.
	 * @details Without SDKPlugin, builds the Editor and Game. With an SDK
	 * plugin, prepares Editor metadata and verifies its Runtime in the Game.
	 */
	static nlohmann::json BuildDevelopment(UEHookTarget Host, const std::filesystem::path& Workspace,
	                                       const std::filesystem::path& SDKPlugin);
};
} // namespace Mod::BuildTool
