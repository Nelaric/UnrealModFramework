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

/// Shared preparation limit used while scanning and verifying archives.
struct FPreparationBudget
{
	/// Absolute deadline in the FPlatformTime::Seconds clock domain.
	double Deadline;
	/// Optional cancellation flag borrowed for the preparation operation.
	const TAtomic<bool>* Cancellation = nullptr;

	/// Whether cancellation was requested or the deadline was reached.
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
