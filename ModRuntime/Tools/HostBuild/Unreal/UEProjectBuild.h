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

class UEProjectBuild
{
public:
	/// Prepares local metadata and builds a specific project target through MBT.
	static void Build(UEHookTarget Target);
	/// Builds an isolated native Editor and Game from a snapshot of the host project.
	/// Selects UE's default target or the only unambiguous candidate.
	static std::string ChooseTarget(const nlohmann::json& Types, std::string_view Type, const std::string& Preferred);
	static nlohmann::json BuildDevelopment(UEHookTarget Host, const std::filesystem::path& Workspace,
	                                       const std::filesystem::path& SDKPlugin);
};
} // namespace Mod::BuildTool
