// Copyright (c) 2026 Nelaric Contributors
/** @file DevelopmentPluginBuild.h
 * @brief Starts authoring plugin builds from the Editor.
 * @details Part of the ModFrameworkEditor module.
 */
#pragma once

#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"

/// Integrates development SDK builds with the running Unreal Editor.
namespace Mod::FrameworkEditor
{
/// Launch data for the Editor's author SDK preparation process.
struct FDevelopmentPluginBuild
{
	/// Selected native executable or platform shell.
	FString Executable;
	/// Encoded arguments for that executable.
	FString Arguments;

	/** @brief Selects the local author SDK command for this Editor session.
	 * @param PluginDirectory Installed ModFramework plugin directory.
	 * @param EngineDirectory Engine root used for the SDK target.
	 * @param ProjectFile Existing host project descriptor.
	 * @param OutBuild Receives the command when its inputs are usable.
	 * @param OutError Receives the reason preparation failed.
	 * @return True when the command can be launched by the caller.
	 */
	static bool TryPrepare(const FString& PluginDirectory, const FString& EngineDirectory, const FString& ProjectFile,
	                       FDevelopmentPluginBuild& OutBuild, FText& OutError);
};
} // namespace Mod::FrameworkEditor
