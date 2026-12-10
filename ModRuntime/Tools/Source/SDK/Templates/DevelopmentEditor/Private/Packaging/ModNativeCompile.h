// Copyright (c) 2026 Nelaric Contributors
/** @file ModNativeCompile.h */
#pragma once

#include "CoreMinimal.h"

namespace Mod::Editor
{
struct FModCookTarget;
struct FModNativeSources;

/** @brief Builds the staged native Mod sources for one cook target.
 * @param Deadline Absolute FPlatformTime::Seconds deadline for compilation.
 * @param OutLibrary Path to the native library on success.
 * @return True on success; OutError describes failures.
 */
bool CompileModNative(const FModNativeSources& Sources, const FModCookTarget& Target, const FString& SDK,
                      const FString& MacMinimum, const FString& TargetWork, double Deadline, FString& OutLibrary,
                      FString& OutError);
} // namespace Mod::Editor
