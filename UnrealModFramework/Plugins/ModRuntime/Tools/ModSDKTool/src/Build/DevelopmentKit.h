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
	/// Builds the authoring kit from validated target generations.
	static nlohmann::json BuildFromEditor(const std::filesystem::path& TaskFile);
	/// Builds and verifies the standalone integration kit using isolated UE targets.
	static nlohmann::json Build(const std::filesystem::path& Project, const std::filesystem::path& Engine);
};
} // namespace Mod::SdkTool
