// Copyright (c) 2026 Nelaric Contributors
/** @file ModProjectCook.h */
#pragma once

#include "CoreMinimal.h"

class FJsonObject;

namespace Mod::Editor
{
struct FModCookTarget;

/** @brief Stages the SDK and a project descriptor for the Mod cook.
 * @param WorkDirectory Staging root that owns the temporary project files.
 * @param OutProject Path to the staged descriptor on success.
 * @return True if the descriptor was saved. Failure can leave partial files
 * in WorkDirectory, which the caller owns.
 */
bool PrepareModCookProject(const FString& WorkDirectory, const FString& ModName, const FString& SDKDirectory,
                           FString& OutProject);
/** @brief Cooks one target and stages its Pak or IoStore payloads.
 * @param Deadline Absolute FPlatformTime::Seconds deadline for the tools.
 * @param OutStage Stage root containing the cook platform directory.
 * @details Uses DLC cooking to select the isolated Mod mount against an
 * empty cooked base. The caller owns any partially staged files on failure.
 */
bool CookModTarget(const FString& Project, const FString& ModName, const FModCookTarget& Target,
                   const FJsonObject& Release, const FString& TargetWork, double Deadline, FString& OutStage);
} // namespace Mod::Editor
