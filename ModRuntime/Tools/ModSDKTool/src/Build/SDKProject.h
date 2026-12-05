// Copyright (c) 2026 Nelaric Contributors
/** @file SDKProject.h */
#pragma once

#include <filesystem>
#include <nlohmann/json.hpp>

namespace Mod::SDKTool
{
struct SDKRequest;

class SDKProject
{
public:
	/// Loads project settings and resolves SDK inputs from existing UBT generations.
	static void Resolve(const std::filesystem::path& Directory, const nlohmann::json& Profiles, SDKRequest& Request);
	/// Finds MBT from the installed tools or the project plugin.
	static std::filesystem::path FindBuildTool(const std::filesystem::path& Project);
};
} // namespace Mod::SDKTool
