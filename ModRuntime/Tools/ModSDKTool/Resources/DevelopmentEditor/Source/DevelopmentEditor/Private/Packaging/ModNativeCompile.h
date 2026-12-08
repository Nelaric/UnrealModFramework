// Copyright (c) 2026 Nelaric Contributors
#pragma once

#include "CoreMinimal.h"

namespace Mod::Editor
{
struct FModCookTarget;
struct FModNativeSources;

bool CompileModNative(const FModNativeSources& Sources, const FModCookTarget& Target, const FString& SDK,
                      const FString& MacMinimum, const FString& TargetWork, double Deadline, FString& OutLibrary,
                      FString& OutError);
} // namespace Mod::Editor
