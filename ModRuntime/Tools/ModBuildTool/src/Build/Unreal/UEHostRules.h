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
	/// Stages the source roots registered by a stock UBT target.
	static void StageSources(const std::filesystem::path& Project, std::string_view Target, std::string_view Platform,
	                         std::string_view Configuration);
};
} // namespace Mod::BuildTool
