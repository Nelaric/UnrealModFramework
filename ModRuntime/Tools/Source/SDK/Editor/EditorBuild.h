// Copyright (c) 2026 Nelaric Contributors
/** @file EditorBuild.h
 * @brief Builds the development plugin for the selected Editor target.
 * @details Part of ModTool's SDK generation and packaging.
 */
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
	/// Compatibility tool for standalone Editor-plugin commands.
	fs::path MBT;
	/// Unreal host platform for the Editor target.
	std::string Platform;
	/// Native architecture of the Editor binary.
	std::string Architecture;
	/// Build identity read from the author Editor module manifest.
	std::string BuildId;
	/// Maximum runtime for each native tool invocation.
	unsigned TimeoutSeconds = 1800;
	/// Filesystem location for cancellation used by the editor build.
	fs::path CancellationFile;
};
} // namespace Mod::SDKTool
