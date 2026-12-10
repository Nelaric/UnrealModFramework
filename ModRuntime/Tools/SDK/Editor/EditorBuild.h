// Copyright (c) 2026 Nelaric Contributors
/** @file EditorBuild.h */
#pragma once

#include <filesystem>
#include <string>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;

/// Native tools and author Editor identity for an Unreal plugin build.
struct EditorBuild
{
	/// Actual engine-provided .NET host.
	fs::path Dotnet;
	/// Actual UE AutomationTool assembly.
	fs::path AutomationTool;
	/// Explicit compatibility executable used by the standalone Editor-plugin commands.
	fs::path MBT;
	/// Unreal host platform for the Editor target.
	std::string Platform;
	/// Native architecture of the Editor binary.
	std::string Architecture;
	/// Build identity read from the author Editor module manifest.
	std::string BuildId;
	/// Maximum runtime for each native tool invocation.
	unsigned TimeoutSeconds = 1800;
	fs::path CancellationFile;
};
} // namespace Mod::SDKTool
