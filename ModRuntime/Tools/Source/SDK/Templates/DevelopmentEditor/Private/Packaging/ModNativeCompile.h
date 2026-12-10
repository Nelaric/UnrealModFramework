// Copyright (c) 2026 Nelaric Contributors
/** @file ModNativeCompile.h */
#pragma once

#include "CoreMinimal.h"

namespace Mod::Editor
{
struct FModCookTarget;
struct FModNativeSources;

/// Compiles the staged native source against one SDK target variant.
bool CompileModNative(const FModNativeSources& Sources, const FModCookTarget& Target, const FString& SDK,
                      const FString& MacMinimum, const FString& TargetWork, double Deadline, FString& OutLibrary,
                      FString& OutError);
} // namespace Mod::Editor
