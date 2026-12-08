// Copyright (c) 2026 Nelaric Contributors
#pragma once

#include "CoreMinimal.h"

namespace Mod::Editor
{
struct FModPackageRequest;

struct FProjectModStage
{
	FString ContentDirectory;
	TMap<FName, FString> MigratedPackages;
};

bool RunPackagingProcess(const FString& Executable, const FString& Arguments, double Deadline,
                         const FString& WorkingDirectory = {});
bool StageProjectContent(const FModPackageRequest& Request, const FString& WorkDirectory, FProjectModStage& OutStage,
                         bool bNativeOnlyAllowed = false);
} // namespace Mod::Editor
