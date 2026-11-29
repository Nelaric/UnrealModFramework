// Copyright (c) 2026 Nelaric Contributors
/** @file UnrealDotnet.h */
#pragma once

#include <filesystem>
#include <map>
#include <string>

namespace Mod::BuildTool
{
class UnrealDotnet
{
public:
	/// Resolves the local .NET host for the given Unreal Engine directory.
	static std::filesystem::path Find(const std::filesystem::path& Engine,
	                                  const std::map<std::string, std::string>& Environment);
};
} // namespace Mod::BuildTool
