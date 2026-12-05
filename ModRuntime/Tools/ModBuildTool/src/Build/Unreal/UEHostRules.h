// Copyright (c) 2026 Nelaric Contributors
/** @file UEHostRules.h */
#pragma once

#include <filesystem>
#include <string_view>

namespace Mod::BuildTool
{
class UEHostRules
{
public:
	/// Prepares module dependencies and reports whether any module declares native exports.
	static bool Prepare(const std::filesystem::path& Project);
	/// Reports whether the project requires managed export generation and Hook compilation.
	static bool RequiresManagedBuild(const std::filesystem::path& Project);
	/// Rejects a direct UBT build that would omit host generation or Hook substitution.
	static void Guard(const std::filesystem::path& Project);
	/// Stages the source roots registered by a stock UBT target.
	static void StageSources(const std::filesystem::path& Project, std::string_view Target, std::string_view Platform,
	                         std::string_view Configuration);
};
} // namespace Mod::BuildTool
