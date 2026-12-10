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
	/// Selects UE's default target or the only unambiguous candidate.
	static std::string ChooseTarget(const nlohmann::json& Types, std::string_view Type, const std::string& Preferred);
	/**
	 * @brief Builds Editor and Game from a workspace mirror of the host project.
	 * @param SDKPlugin Optional generated plugin staged with the host for
	 * verification.
	 * @pre The workspace must be empty on first use or owned by this project and
	 * engine.
	 */
	static nlohmann::json BuildDevelopment(UEHookTarget Host, const std::filesystem::path& Workspace,
	                                       const std::filesystem::path& SDKPlugin);
};
} // namespace Mod::BuildTool
