// Copyright (c) 2026 Nelaric Contributors
#pragma once

#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "Misc/Optional.h"

namespace Mod::RuntimeEditor
{
struct FDevelopmentPluginBuild
{
	FString Executable;
	FString Arguments;
	FString PackageDirectory;

	static bool TryPrepare(const FString& PluginDirectory, const FString& EngineDirectory,
	                       const FString& SavedDirectory, const TOptional<FString>& SystemDotnetRoot,
	                       FDevelopmentPluginBuild& OutBuild, FText& OutError);
};
} // namespace Mod::RuntimeEditor
