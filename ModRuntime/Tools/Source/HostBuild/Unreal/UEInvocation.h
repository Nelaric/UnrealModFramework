// Copyright (c) 2026 Nelaric Contributors
/** @file UEInvocation.h */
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
	/// Canonicalizes the engine location accepted by host-build commands.
	static std::filesystem::path EngineDirectory(const std::filesystem::path& Location);
	static std::filesystem::path Dotnet(const std::filesystem::path& Engine,
	                                    const std::map<std::string, std::string>& Environment);
	static std::filesystem::path Editor(const std::filesystem::path& Engine);
	/// Finds an existing receipt that matches the full target variant.
	static std::filesystem::path Receipt(const std::filesystem::path& Project, const UEHookTarget& Target);
	/// Waits for a UE subprocess and reports a nonzero exit with its stage.
	static void Run(const std::filesystem::path& Executable, const std::vector<std::string>& Arguments,
	                const std::filesystem::path& Directory, const std::map<std::string, std::string>& Environment,
	                std::string_view Stage);
};
} // namespace Mod::BuildTool
