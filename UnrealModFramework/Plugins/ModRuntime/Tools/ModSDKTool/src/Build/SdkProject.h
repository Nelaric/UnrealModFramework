// Copyright (c) 2026 Nelaric Contributors
/** @file SdkProject.h */
#pragma once

#include <filesystem>
#include <nlohmann/json.hpp>

namespace Mod::SdkTool
{
struct SdkRequest;

class SdkProject
{
public:
	/// Loads project settings and resolves SDK inputs from existing UBT generations.
	static void Resolve(const std::filesystem::path& Directory, const nlohmann::json& Profiles, SdkRequest& Request);
	/// Finds MBT from the installed tools or the project plugin.
	static std::filesystem::path FindBuildTool(const std::filesystem::path& ProjectRoot);
};
} // namespace Mod::SdkTool
