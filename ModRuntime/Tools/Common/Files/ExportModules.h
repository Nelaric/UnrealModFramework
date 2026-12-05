// Copyright (c) 2026 Nelaric Contributors
/** @file ExportModules.h */
#pragma once

#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace Mod::Tools
{
/// Module roots selected for export discovery beside a UE project.
struct ExportModules
{
	std::map<std::string, std::filesystem::path> Modules;
	std::vector<std::filesystem::path> PluginDescriptors;

	/// Sorted absolute rules paths for incremental discovery.
	std::set<std::string> RulesFiles() const;

	/// Resolves a project plugin by name or descriptor path from the project search paths.
	static std::filesystem::path FindProjectPlugin(const std::filesystem::path& Project, const std::string& Name,
	                                               bool bRequired = true);

	/// Reads <project>.modexport and discovers UE module rules under the selected Source trees.
	static ExportModules Discover(const std::filesystem::path& Project);
	/// Lists build rules even when the module's exports are explicitly disabled.
	static ExportModules DiscoverBuildRules(const std::filesystem::path& Project);
};
} // namespace Mod::Tools
