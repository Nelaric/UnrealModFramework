// Copyright (c) 2026 Nelaric Contributors
/** @file ModProjectPackage.h
 * @brief Resolves package inputs for a development Mod project.
 * @details Part of ModTool's author SDK templates.
 */
#pragma once

#include "CoreMinimal.h"

namespace Mod::Editor
{
struct FModPackageRequest;

/// Captures content paths and migrated packages for the staged plugin.
struct FProjectModStage
{
	/// Filesystem location for content used by the project mod stage.
	FString ContentDirectory;
	/// Lookup table for migrated packages maintained by the project mod stage.
	TMap<FName, FString> MigratedPackages;
};

/** @brief Waits for a child packaging process and forwards its log output.
 * @param Deadline Absolute FPlatformTime::Seconds value, shared by stages.
 * @return True on a zero exit before cancellation. Expiry requests
 * termination of the child process tree.
 * @param Executable Executable supplied for the current operation.
 * @param Arguments Arguments supplied to the selected tool or process.
 * @param WorkingDirectory Directory from which relative process paths are
 * resolved.
 */
bool RunPackagingProcess(const FString& Executable, const FString& Arguments, double Deadline,
                         const FString& WorkingDirectory = {});
/** @brief Migrates saved project content into the staged Mod plugin.
 * @details The plugin directory must be new. The caller owns cleanup of the
 * private workspace, including any files created before failure.
 * @param Request Inputs already selected for this operation.
 * @param WorkDirectory Work directory supplied for the current operation.
 * @param OutStage Destination for the stage.
 * @param bNativeOnlyAllowed Whether to apply the native only allowed
 * behavior.
 * @return Whether author SDK generation accepted the requested operation.
 */
bool StageProjectContent(const FModPackageRequest& Request, const FString& WorkDirectory, FProjectModStage& OutStage,
                         bool bNativeOnlyAllowed = false);
} // namespace Mod::Editor
