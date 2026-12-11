// Copyright (c) 2026 Nelaric Contributors
/** @file ModNativeCompile.h
 * @brief Compiles the native code included in a Mod package.
 * @details Part of ModTool's author SDK templates.
 */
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
 * @param Sources Sources supplied for the current operation.
 * @param Target Target supplied for the current operation.
 * @param SDK SDK supplied for the current operation.
 * @param MacMinimum Mac minimum supplied for the current operation.
 * @param TargetWork Target work supplied for the current operation.
 * @param OutError Destination for the error.
 */
bool CompileModNative(const FModNativeSources& Sources, const FModCookTarget& Target, const FString& SDK,
                      const FString& MacMinimum, const FString& TargetWork, double Deadline, FString& OutLibrary,
                      FString& OutError);
} // namespace Mod::Editor
