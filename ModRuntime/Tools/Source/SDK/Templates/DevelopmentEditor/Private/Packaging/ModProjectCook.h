// Copyright (c) 2026 Nelaric Contributors
/** @file ModProjectCook.h
 * @brief Cooks the project assets selected for an author package.
 * @details Part of ModTool's author SDK templates.
 */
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
 * @param ModName Mod name supplied for the current operation.
 * @param SDKDirectory SDK directory supplied for the current operation.
 */
bool PrepareModCookProject(const FString& WorkDirectory, const FString& ModName, const FString& SDKDirectory,
                           FString& OutProject);
/** @brief Cooks one target and stages its Pak or IoStore payloads.
 * @param Deadline Absolute FPlatformTime::Seconds deadline for the tools.
 * @param OutStage Stage root containing the cook platform directory.
 * @details Uses DLC cooking to select the isolated Mod mount against an
 * empty cooked base. The caller owns any partially staged files on failure.
 * @param Project Unreal project used as the input scope for the operation.
 * @param ModName Mod name supplied for the current operation.
 * @param Target Target supplied for the current operation.
 * @param Release Release supplied for the current operation.
 * @param TargetWork Target work supplied for the current operation.
 * @return Whether author SDK generation accepted the requested operation.
 */
bool CookModTarget(const FString& Project, const FString& ModName, const FModCookTarget& Target,
                   const FJsonObject& Release, const FString& TargetWork, double Deadline, FString& OutStage);
} // namespace Mod::Editor
