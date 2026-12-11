// Copyright (c) 2026 Nelaric Contributors
/** @file ProjectDescriptor.h
 * @brief Reads the Unreal project descriptor used by tool workflows.
 * @details Part of ModTool's shared native utilities.
 */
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
	/** @brief Reads UE JSON and normalizes the field names used by the host tools.
	 * @param Project Unreal project used as the input scope for the operation.
	 * @return JSON result for read.
	 */
	static nlohmann::json Read(const std::filesystem::path& Project);

	/** @brief Resolves configured plugin search roots relative to the project.
	 * @param Project Unreal project used as the input scope for the operation.
	 * @param Descriptor Descriptor supplied for the current operation.
	 * @return The additional plugin roots selected for ModTool's shared native
	 * utilities.
	 */
	static std::vector<std::filesystem::path> AdditionalPluginRoots(const std::filesystem::path& Project,
	                                                                const nlohmann::json& Descriptor);

	/** @brief Lists sorted plugin descriptors from the project's plugin roots.
	 * @param Project Unreal project used as the input scope for the operation.
	 * @return The plugins selected for ModTool's shared native utilities.
	 */
	static std::vector<std::filesystem::path> FindPlugins(const std::filesystem::path& Project);

	/** @brief Locates a project plugin by its Unreal plugin name.
	 * @param Project Unreal project used as the input scope for the operation.
	 * @param Name Name supplied for the current operation.
	 * @return Path to the plugin.
	 */
	static std::filesystem::path FindPlugin(const std::filesystem::path& Project, const std::string& Name);
};
} // namespace Mod::Tools
