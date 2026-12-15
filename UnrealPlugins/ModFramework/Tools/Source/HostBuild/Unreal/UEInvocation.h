// Copyright (c) 2026 Nelaric Contributors
/** @file UEInvocation.h
 * @brief Builds and runs native Unreal tool invocations.
 * @details Part of ModTool's host build tools.
 */
#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace Mod::BuildTool
{
struct UEHookTarget;

/// Resolves Unreal tool paths and runs child commands for host workflows.
class UEInvocation
{
public:
	/** @brief Canonicalizes the engine location accepted by host-build commands.
	 * @param Location Location supplied for the current operation.
	 * @return Path to the engine directory.
	 */
	static std::filesystem::path EngineDirectory(const std::filesystem::path& Location);
	/** @brief Handles dotnet for the Unreal invocation.
	 * @param Engine Unreal Engine installation used by the selected build.
	 * @param Environment Environment supplied for the current operation.
	 * @return Path to the dotnet.
	 */
	static std::filesystem::path Dotnet(const std::filesystem::path& Engine,
	                                    const std::map<std::string, std::string>& Environment);
	/** @brief Returns the editor associated with the Unreal invocation.
	 * @param Engine Unreal Engine installation used by the selected build.
	 * @return Path to the editor.
	 */
	static std::filesystem::path Editor(const std::filesystem::path& Engine);
	/** @brief Finds an existing receipt that matches the full target variant.
	 * @param Project Unreal project used as the input scope for the operation.
	 * @param Target Target supplied for the current operation.
	 * @return Path to the receipt.
	 */
	static std::filesystem::path Receipt(const std::filesystem::path& Project, const UEHookTarget& Target);
	/** @brief Waits for a UE subprocess and reports a nonzero exit with its stage.
	 * @param Executable Executable supplied for the current operation.
	 * @param Arguments Arguments supplied to the selected tool or process.
	 * @param Directory Directory used to resolve the paths for this operation.
	 * @param Environment Environment supplied for the current operation.
	 * @param Stage Dispatch stage at which the callback or action applies.
	 */
	static void Run(const std::filesystem::path& Executable, const std::vector<std::string>& Arguments,
	                const std::filesystem::path& Directory, const std::map<std::string, std::string>& Environment,
	                std::string_view Stage);
};
} // namespace Mod::BuildTool
