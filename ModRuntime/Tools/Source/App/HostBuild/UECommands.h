// Copyright (c) 2026 Nelaric Contributors
/** @file UECommands.h
 * @brief Dispatches Unreal build and metadata handoff commands.
 * @details Part of ModTool's command-line interface.
 */
#pragma once

#include "App/HostBuild/CommandArguments.h"

namespace Mod::BuildTool
{
/// Adapts host builds and metadata workflows to UBT command lines.
class UECommands
{
public:
	/** @brief Prepares the metadata used by the Unreal commands.
	 * @param Command Command supplied for the current operation.
	 * @return Prepare metadata value produced by the operation.
	 */
	static int PrepareMetadata(const CommandArguments& Command);
	/** @brief Processes the native build metadata for the Unreal commands.
	 * @param Command Command supplied for the current operation.
	 * @return Process native build metadata value produced by the operation.
	 */
	static int ProcessNativeBuildMetadata(const CommandArguments& Command);
	/** @brief Validates the metadata for the Unreal commands.
	 * @param Command Command supplied for the current operation.
	 * @return Validate metadata value produced by the operation.
	 */
	static int ValidateMetadata(const CommandArguments& Command);
	/** @brief Builds the target used by the Unreal commands.
	 * @param Command Command supplied for the current operation.
	 * @return Target value produced by the operation.
	 */
	static int BuildTarget(const CommandArguments& Command);
	/** @brief Handles rewrite native compile actions for the Unreal commands.
	 * @param Command Command supplied for the current operation.
	 * @return Rewrite native compile actions value produced by the operation.
	 */
	static int RewriteNativeCompileActions(const CommandArguments& Command);
	/** @brief Exports the Unreal actions for the Unreal commands.
	 * @param Command Command supplied for the current operation.
	 * @return Export Unreal actions value produced by the operation.
	 */
	static int ExportUEActions(const CommandArguments& Command);
	/** @brief Executes the Unreal actions for the Unreal commands.
	 * @param Command Command supplied for the current operation.
	 * @return Execute Unreal actions value produced by the operation.
	 */
	static int ExecuteUEActions(const CommandArguments& Command);
	/** @brief Refreshes the watches for the Unreal commands.
	 * @param Command Command supplied for the current operation.
	 * @return Refresh watches value produced by the operation.
	 */
	static int RefreshWatches(const CommandArguments& Command);
	/** @brief Handles finalize target for the Unreal commands.
	 * @param Command Command supplied for the current operation.
	 * @return Finalize target value produced by the operation.
	 */
	static int FinalizeTarget(const CommandArguments& Command);
	/** @brief Handles editor build witness for the Unreal commands.
	 * @param Command Command supplied for the current operation.
	 * @return Editor build witness value produced by the operation.
	 */
	static int EditorBuildWitness(const CommandArguments& Command);
	/** @brief Runs the editor SDK task for the Unreal commands.
	 * @param Command Command supplied for the current operation.
	 * @return Run editor SDK task value produced by the operation.
	 */
	static int RunEditorSDKTask(const CommandArguments& Command);
	/** @brief Stages the host sources used by the Unreal commands.
	 * @param Command Command supplied for the current operation.
	 * @return Stage host sources value produced by the operation.
	 */
	static int StageHostSources(const CommandArguments& Command);
	/** @brief Builds the project used by the Unreal commands.
	 * @param Command Command supplied for the current operation.
	 * @return Project value produced by the operation.
	 */
	static int BuildProject(const CommandArguments& Command);
	/** @brief Builds the development host used by the Unreal commands.
	 * @param Command Command supplied for the current operation.
	 * @return Development host value produced by the operation.
	 */
	static int BuildDevelopmentHost(const CommandArguments& Command);
	/** @brief Prepares the author contracts used by the Unreal commands.
	 * @param Command Command supplied for the current operation.
	 * @return Prepare author contracts value produced by the operation.
	 */
	static int PrepareAuthorContracts(const CommandArguments& Command);
};
} // namespace Mod::BuildTool
