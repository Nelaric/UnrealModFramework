// Copyright (c) 2026 Nelaric Contributors
#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class FJsonValue;

namespace Mod::Editor
{
struct FModNativeSources
{
	FString SDKHeaders;
	FString Root;
	FString Generated;
	TArray<FString> Units;
	TArray<FString> IncludeDirectories;
	TArray<FString> ModuleAPIMacros;
	TSet<FString> ReflectedBases;
	TSet<FString> Identifiers;
	TSet<FString> StringLiterals;
	bool bReflected = false;
};

/// Freezes standalone C/C++ sources and generates Native SDK registrations.
bool PrepareModNativeSources(const FString& SDK, const FString& Work, FModNativeSources& OutSources,
                             TArray<TSharedPtr<FJsonValue>>& OutInventory, FString& OutError);
TSharedRef<FJsonObject> DeclareNativeContracts(const FModNativeSources& Sources, const FJsonObject& Settings);
} // namespace Mod::Editor
