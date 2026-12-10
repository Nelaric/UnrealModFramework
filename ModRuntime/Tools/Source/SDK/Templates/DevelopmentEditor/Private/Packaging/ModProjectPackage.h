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

/**
 * @brief Waits for a packaging child until its absolute deadline.
 * @param Deadline Monotonic time in seconds from FPlatformTime::Seconds.
 * @return True only when the process finishes successfully before the
 * timeout.
 */
bool RunPackagingProcess(const FString& Executable, const FString& Arguments, double Deadline,
                         const FString& WorkingDirectory = {});
/// Creates a temporary plugin and migrates the author's content into it.
bool StageProjectContent(const FModPackageRequest& Request, const FString& WorkDirectory, FProjectModStage& OutStage,
                         bool bNativeOnlyAllowed = false);
} // namespace Mod::Editor
