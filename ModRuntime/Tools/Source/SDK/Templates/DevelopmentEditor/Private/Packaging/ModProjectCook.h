// Copyright (c) 2026 Nelaric Contributors
/** @file ModProjectCook.h */
#pragma once

#include "CoreMinimal.h"

class FJsonObject;

namespace Mod::Editor
{
struct FModCookTarget;

/// Prepares an authoring project for an isolated Mod content mount.
bool PrepareModCookProject(const FString& WorkDirectory, const FString& ModName, const FString& SDKDirectory,
                           FString& OutProject);
/// Cooks one staged Mod target using its matched release SDK.
bool CookModTarget(const FString& Project, const FString& ModName, const FModCookTarget& Target,
                   const FJsonObject& Release, const FString& TargetWork, double Deadline, FString& OutStage);
} // namespace Mod::Editor
