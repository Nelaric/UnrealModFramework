// Copyright (c) 2026 Nelaric Contributors
/** @file ReleaseSDK.h */
#pragma once

#include <filesystem>
#include <nlohmann/json.hpp>

namespace Mod::SDKTool
{
/// Publishes the release inputs used to cook DLC against a staged Game.
class ReleaseSDK
{
public:
	/// Publishes DLC cook inputs and installs the metadata beside a staged Game.
	static nlohmann::json Publish(const std::filesystem::path& Bundle, const std::filesystem::path& Link,
	                              const std::filesystem::path& Registry, const std::filesystem::path& StagedProject,
	                              const std::filesystem::path& Support, const std::filesystem::path& Output);
};
} // namespace Mod::SDKTool
