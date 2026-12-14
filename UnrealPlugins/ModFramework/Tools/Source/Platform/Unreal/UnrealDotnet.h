// Copyright (c) 2026 Nelaric Contributors
/** @file UnrealDotnet.h
 * @brief Resolves the .NET runtime used by Unreal build tooling.
 * @details Part of ModTool's platform adapters.
 */
#pragma once

#include <filesystem>
#include <map>
#include <string>

namespace Mod::BuildTool
{
/// Resolves the .NET runtime used by Unreal build tooling.
class UnrealDotnet
{
public:
	/** @brief Resolves the local .NET host for the given Unreal Engine directory.
	 * @param Engine Unreal Engine installation used by the selected build.
	 * @param Environment Environment supplied for the current operation.
	 * @return Path to the find.
	 */
	static std::filesystem::path Find(const std::filesystem::path& Engine,
	                                  const std::map<std::string, std::string>& Environment);
};
} // namespace Mod::BuildTool
