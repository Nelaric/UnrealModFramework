// Copyright (c) 2026 Nelaric Contributors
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
bool CookModTarget(const FString& Project, const FString& ModName, const FModCookTarget& Target,
                   const FJsonObject& Release, const FString& TargetWork, double Deadline, FString& OutStage);
} // namespace Mod::Editor
