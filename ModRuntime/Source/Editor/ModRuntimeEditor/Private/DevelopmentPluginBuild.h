// Copyright (c) 2026 Nelaric Contributors
#pragma once

#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"

namespace Mod::RuntimeEditor
{
struct FDevelopmentPluginBuild
{
	FString Executable;
	FString Arguments;
	FString OutputDirectory;
	FString SDKTool;

	static bool TryPrepare(const FString& PluginDirectory, const FString& EngineDirectory, const FString& ProjectFile,
	                       const FString& TaskFile, FDevelopmentPluginBuild& OutBuild, FText& OutError);
};
} // namespace Mod::RuntimeEditor
