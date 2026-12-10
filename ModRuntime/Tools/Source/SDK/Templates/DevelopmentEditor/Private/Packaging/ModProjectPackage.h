// Copyright (c) 2026 Nelaric Contributors
/** @file ModProjectPackage.h */
#pragma once

#include "CoreMinimal.h"

namespace Mod::Editor
{
struct FModPackageRequest;

/// Captures content paths and migrated packages for the staged plugin.
struct FProjectModStage
{
	FString ContentDirectory;
	TMap<FName, FString> MigratedPackages;
};

/** @brief Waits for a child packaging process and forwards its log output.
 * @param Deadline Absolute FPlatformTime::Seconds value, shared by stages.
 * @return True on a zero exit before cancellation. Expiry requests
 * termination of the child process tree.
 */
bool RunPackagingProcess(const FString& Executable, const FString& Arguments, double Deadline,
                         const FString& WorkingDirectory = {});
/** @brief Migrates saved project content into the staged Mod plugin.
 * @details The plugin directory must be new. The caller owns cleanup of the
 * private workspace, including any files created before failure.
 */
bool StageProjectContent(const FModPackageRequest& Request, const FString& WorkDirectory, FProjectModStage& OutStage,
                         bool bNativeOnlyAllowed = false);
} // namespace Mod::Editor
