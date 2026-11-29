// Copyright (c) 2026 Nelaric Contributors
/** @file UeProjectBuild.h */
#pragma once

#include <filesystem>
#include <nlohmann/json.hpp>

namespace Mod::BuildTool
{
struct UeHookTarget;

class UeProjectBuild
{
public:
	/// Prepares local metadata and builds a specific project target through MBT.
	static void Build(UeHookTarget Target);
	/// Builds an isolated native Editor and Game from a snapshot of the host project.
	static nlohmann::json BuildDevelopment(UeHookTarget Host, const std::filesystem::path& Workspace,
	                                       const std::filesystem::path& SdkPlugin);
};
} // namespace Mod::BuildTool
