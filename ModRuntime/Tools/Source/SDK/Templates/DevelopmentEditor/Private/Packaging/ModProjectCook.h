// Copyright (c) 2026 Nelaric Contributors
/** @file ModProjectCook.h
 * @brief Cooks the project assets selected for an author package.
 * @details Part of ModTool's author SDK templates.
 */
#pragma once

#include "CoreMinimal.h"

class FJsonObject;

/// Target selection and content cooking for the installed author SDK.
namespace Mod::Editor
{
struct FModCookTarget;

/** @brief Selects the host desktop targets and available SDK-declared mobile
 * flavors in wire order.
 * @param Game Game project settings embedded in the SDK.
 * @param bHasNative Whether this package requires a native library on every
 * target.
 * @param OutTargets Receives the ordered subset of the catalog.
 * @param OutError Reason for failure.
 * @validation Checks the cook target list and skips mobile cookers
 * unavailable on this host.
 * @return True if the build has a nonempty target set.
 */
bool SelectModCookTargets(const FJsonObject& Game, bool bHasNative, TArray<FModCookTarget>& OutTargets,
                          FString& OutError);

/** @brief Copies the SDK and enables the staged plugin in a private copy of
 * the author project.
 * @param WorkDirectory Workspace containing the migrated plugin.
 * @param PluginName GUID-derived name of the staged plugin.
 * @param SDKDirectory Directory of the installed SDK.
 * @param OutProject Path to the staged descriptor, retaining the original
 * project filename.
 * @validation Reads the source descriptor and checks the staged file
 * operations.
 * @failure The caller owns any partial workspace.
 * @return True if the descriptor was saved.
 */
bool PrepareModCookProject(const FString& WorkDirectory, const FString& PluginName, const FString& SDKDirectory,
                           FString& OutProject);
/** @brief Cooks one target as isolated DLC and stages its Pak or IoStore
 * containers.
 * @pre PrepareModCookProject succeeded and Release describes Target.
 * @param Project Staged project descriptor.
 * @param PluginName GUID-derived plugin name used for the DLC mount and
 * container names.
 * @param Target Selected platform, architecture and cook flavor.
 * @param Release Game metadata specifying the target backend.
 * @param TargetWork Private workspace for this target including its cook
 * flavor.
 * @param Deadline Absolute FPlatformTime::Seconds deadline for child
 * processes.
 * @param OutStage Stage root containing the cook platform directory.
 * @failure The caller owns any partial workspace.
 * @return True when the cook and container tools succeeded.
 */
bool CookModTarget(const FString& Project, const FString& PluginName, const FModCookTarget& Target,
                   const FJsonObject& Release, const FString& TargetWork, double Deadline, FString& OutStage);
} // namespace Mod::Editor
