// Copyright (c) 2026 Nelaric Contributors
/** @file DevelopmentSDK.h */
#pragma once

#include <filesystem>
#include <nlohmann/json.hpp>

namespace Mod::SDKTool
{
/// Coordinates artifact preparation, verification and SDK publication.
class DevelopmentSDK
{
public:
	/// Builds a versioned SDK from the project's existing target generations.
	static nlohmann::json BuildExisting(const std::filesystem::path& Directory);
	/// Builds the authoring SDK from validated target generations.
	static nlohmann::json BuildFromEditor(const std::filesystem::path& TaskFile);
	/// Builds the integration SDK and verifies it with isolated UE targets.
	static nlohmann::json Build(const std::filesystem::path& Project, const std::filesystem::path& Engine);
	/// Builds the copy-ready plugin for the author Editor on this platform.
	static nlohmann::json BuildAuthor(const std::filesystem::path& Project, const std::filesystem::path& Engine);
};
} // namespace Mod::SDKTool
