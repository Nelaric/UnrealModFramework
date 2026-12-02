// Copyright (c) 2026 Nelaric Contributors
#pragma once

#include "ModLoader.h"
#include "Templates/Atomic.h"

namespace Mod::Loader
{
struct FNativeCode
{
	FString Path;
	FString Digest;
};
} // namespace Mod::Loader

namespace Mod::Loader::Private
{
enum class EBackend : uint8
{
	Pak,
	IoStore,
};

FString InstalledModDirectory();
bool ReadHostBackend(EBackend& OutBackend, FString& Error);

struct FNativeContainer
{
	FString PakPath;
	FString TocPath;
};

struct FPreparedPackage
{
	FString PluginName;
	EBackend Backend = EBackend::Pak;
	FString StageRoot;
	FString ContentRelativePath;
	TArray<FNativeContainer> Containers;
	bool bSkipped = false;
};

struct FPreparationBudget
{
	double Deadline;
	const TAtomic<bool>* Cancellation = nullptr;

	bool IsExpired() const;
};

bool Fail(FLoadResult& Result, ELoadError Error, FString Detail);
bool VerifyNativeExtension(const FMountedPackage& Package);
bool ValidatePolicy(const FLoadPolicy& Policy, FLoadResult& Result);
bool IsSafeRelativePath(FStringView Path);
bool FindArchives(FPreparationBudget Budget, TArray<FString>& Paths, FLoadResult& Result);
bool PrepareArchive(const FLoadPolicy& Policy, FPreparationBudget Budget, FLoadResult& Result,
                    FPreparedPackage& OutPackage, const TSet<FString>* MountedIds = nullptr);
} // namespace Mod::Loader::Private
