// Copyright (c) 2026 Nelaric Contributors
/** @file ProjectDescriptor.h */
#pragma once

#include <filesystem>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace Mod::Tools
{
/// Reads the Unreal project descriptor used for plugin discovery and staging.
class ProjectDescriptor
{
public:
	/// Reads UE JSON and normalizes the field names used by the host tools.
	static nlohmann::json Read(const std::filesystem::path& Project);

	/// Resolves configured plugin search roots relative to the project.
	static std::vector<std::filesystem::path> AdditionalPluginRoots(const std::filesystem::path& Project,
	                                                                const nlohmann::json& Descriptor);

	/// Lists plugin descriptors in the project and its additional plugin directories.
	static std::vector<std::filesystem::path> FindPlugins(const std::filesystem::path& Project);

	/// Locates a project plugin by its Unreal plugin name.
	static std::filesystem::path FindPlugin(const std::filesystem::path& Project, const std::string& Name);
};
} // namespace Mod::Tools
