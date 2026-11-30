// Copyright (c) 2026 Nelaric Contributors
/** @file DevelopmentKit.h */
#pragma once

#include <filesystem>
#include <nlohmann/json.hpp>

namespace Mod::SdkTool
{
class DevelopmentKit
{
public:
	/// Builds and publishes the game's development SDK using isolated UE targets.
	static nlohmann::json Build(const std::filesystem::path& Project, const std::filesystem::path& Engine);
};
} // namespace Mod::SdkTool
