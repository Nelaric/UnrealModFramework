// Copyright (c) 2026 Nelaric Contributors
#pragma once

#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"

namespace Mod::RuntimeEditor
{
/// Launch data for the Editor's author SDK preparation process.
struct FDevelopmentPluginBuild
{
	/// Selected native executable or platform shell.
	FString Executable;
	/// Encoded arguments for that executable.
	FString Arguments;

	/** @brief Selects the local author SDK command for this Editor session.
	 * @param PluginDirectory Installed ModRuntime plugin directory.
	 * @param EngineDirectory Engine root used for the SDK target.
	 * @param ProjectFile Existing host project descriptor.
	 * @param OutBuild Receives the command when its inputs are usable.
	 * @param OutError Receives the reason preparation failed.
	 * @return True when the command can be launched by the caller.
	 */
	static bool TryPrepare(const FString& PluginDirectory, const FString& EngineDirectory, const FString& ProjectFile,
	                       FDevelopmentPluginBuild& OutBuild, FText& OutError);
};
} // namespace Mod::RuntimeEditor
