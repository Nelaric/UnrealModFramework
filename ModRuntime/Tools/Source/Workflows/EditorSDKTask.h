// Copyright (c) 2026 Nelaric Contributors
/** @file EditorSDKTask.h
 * @brief Runs author SDK generation for a running Unreal Editor.
 * @details Part of ModTool's development workflows.
 */
#pragma once

#include <filesystem>
#include <nlohmann/json.hpp>

namespace Mod::BuildTool
{
/// Coordinates an interactive SDK build across a possible Editor restart.
class EditorSDKTask
{
public:
	/** @brief Coordinates one interactive author SDK task.
	 * @param TaskFile Pending task record written by the host Editor.
	 * @details Locks the task and project, validates the current Editor,
	 * and waits for consent before any host update or restart. Failures
	 * after claim are recorded in the task with their terminal stage.
	 */
	static void Run(const std::filesystem::path& TaskFile);
	/** @brief Prepares contracts from an existing host Editor build.
	 * @param Project Host project descriptor.
	 * @param Engine Engine installation used by the host.
	 * @return The verified Editor and Game profile for SDK publication.
	 * @details Uses the host project lock while writing contract stages.
	 */
	static nlohmann::json PrepareAuthorContracts(const std::filesystem::path& Project,
	                                             const std::filesystem::path& Engine);
	/** @brief Revalidates an Editor task's inputs before SDK publication.
	 * @param TaskFile Active BuildingSDK task record.
	 * @details Rejects cancelled tasks and changes to engine identity,
	 * settings, the linked Editor or the Editor and Game metadata.
	 */
	static void ValidatePublishInputs(const std::filesystem::path& TaskFile);
};
} // namespace Mod::BuildTool
