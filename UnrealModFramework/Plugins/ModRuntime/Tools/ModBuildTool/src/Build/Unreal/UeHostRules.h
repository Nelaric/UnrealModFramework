// Copyright (c) 2026 Nelaric Contributors
/** @file UeHostRules.h */
#pragma once

#include <filesystem>

namespace Mod::BuildTool
{
class UeHostRules
{
public:
	/// Prepares the module dependencies before UBT evaluates rules.
	static void Prepare(const std::filesystem::path& Project);
	/// Rejects a direct UBT build that would omit host generation or Hook substitution.
	static void Guard(const std::filesystem::path& Project);
};
} // namespace Mod::BuildTool
