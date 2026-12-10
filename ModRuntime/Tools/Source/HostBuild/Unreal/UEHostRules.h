// Copyright (c) 2026 Nelaric Contributors
/** @file UEHostRules.h
 * @brief Resolves Unreal target and module rules for a host build.
 * @details Part of ModTool's host build tools.
 */
#pragma once

#include <filesystem>
#include <string_view>

namespace Mod::BuildTool
{
/// Resolves Unreal target and module rules for a host build.
class UEHostRules
{
public:
	/** @brief Stages the source roots registered by a stock UBT target.
	 * @param Project Unreal project used as the input scope for the operation.
	 * @param Target Target supplied for the current operation.
	 * @param Platform Target platform used to select compatible artifacts.
	 * @param Configuration Unreal build configuration used to select artifacts.
	 */
	static void StageSources(const std::filesystem::path& Project, std::string_view Target, std::string_view Platform,
	                         std::string_view Configuration);
};
} // namespace Mod::BuildTool
