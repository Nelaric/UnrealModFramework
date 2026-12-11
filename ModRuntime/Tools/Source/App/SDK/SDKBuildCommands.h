// Copyright (c) 2026 Nelaric Contributors
/** @file SDKBuildCommands.h
 * @brief Routes SDK generation and project packaging commands.
 * @details Part of ModTool's command-line interface.
 */
#pragma once

#include <map>
#include <string>

namespace Mod::SDKTool
{
using Options = std::map<std::string, std::string>;

/// Dispatches SDK workflows and writes machine-readable results.
class SDKBuildCommands
{
public:
	/** @brief Handles plan SDK command for the SDK build commands.
	 * @param Options Options controlling the current operation.
	 * @return Plan SDK command value produced by the operation.
	 */
	static int PlanSDKCommand(const Options& Options);
	/** @brief Builds the SDK command used by the SDK build commands.
	 * @param Options Options controlling the current operation.
	 * @return SDK command value produced by the operation.
	 */
	static int BuildSDKCommand(const Options& Options);
	/** @brief Builds the editor development command used by the SDK build
	 * commands.
	 * @param Options Options controlling the current operation.
	 * @return Editor development command value produced by the operation.
	 */
	static int BuildEditorDevelopmentCommand(const Options& Options);
	/** @brief Builds the development command used by the SDK build commands.
	 * @param Options Options controlling the current operation.
	 * @return Development command value produced by the operation.
	 */
	static int BuildDevelopmentCommand(const Options& Options);
	/** @brief Builds the author command used by the SDK build commands.
	 * @param Options Options controlling the current operation.
	 * @return Author command value produced by the operation.
	 */
	static int BuildAuthorCommand(const Options& Options);
	/** @brief Publishes the release command for the SDK build commands.
	 * @param Options Options controlling the current operation.
	 * @return Publish release command value produced by the operation.
	 */
	static int PublishReleaseCommand(const Options& Options);

private:
	/** @brief Runs the SDK build for author SDK generation.
	 * @param bPlan Whether to apply the plan behavior.
	 * @return Run SDK build value produced by the operation.
	 */
	static int RunSDKBuild(bool bPlan);
};
} // namespace Mod::SDKTool
