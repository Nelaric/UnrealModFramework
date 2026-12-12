// Copyright (c) 2026 Nelaric Contributors
// Connects process and PIE lifecycle events to the Mod loader.
#include "ModLoaderModule.h"

#include "Engine/World.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/PlatformProperties.h"
#include "Misc/ConfigCacheIni.h"
#include "ModGameConfig.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Paths.h"
#include "ModLoaderSession.h"
#include "Modules/ModuleManager.h"
#include "Templates/UnrealTemplate.h"

#if WITH_EDITOR
#include "Editor.h"
#endif

DEFINE_LOG_CATEGORY(LogModLoader);

namespace Mod::Loader
{
namespace
{
using Private::Fail;

constexpr TCHAR ConfigSection[] = TEXT("ModLoader");
constexpr int32 MaxCompletionsPerTick = 128;

FLoadPolicy ReadStartupPolicy(FConfigCacheIni& Config)
{
	FLoadPolicy Policy;
	Config.GetArray(ConfigSection, TEXT("TrustedPackageSha256"), Policy.TrustedPackageSha256, Mod::GameModIni());
	TArray<FString> Settings;
	if (Config.GetArray(ConfigSection, TEXT("EnabledMods"), Settings, Mod::GameModIni()) > 0 ||
	    !Config.GetBoolOrDefault(ConfigSection, TEXT("bEnableAllMods"), true, Mod::GameModIni()))
	{
		auto& Enabled = Policy.Selection.Enabled.Emplace();
		for (const FString& Id : Settings)
		{
			Enabled.Add(Private::CanonicalModId(Id));
		}
	}
	Config.GetArray(ConfigSection, TEXT("RequiredMods"), Settings, Mod::GameModIni());
	for (const FString& Id : Settings)
	{
		Policy.Selection.Required.Add(Private::CanonicalModId(Id));
	}
	Config.GetArray(ConfigSection, TEXT("PinnedArchives"), Settings, Mod::GameModIni());
	TArray<FString> VersionPins;
	Config.GetArray(ConfigSection, TEXT("PinnedVersions"), VersionPins, Mod::GameModIni());
	Settings.Append(VersionPins);
	for (const FString& Setting : Settings)
	{
		FString ModId, Digest;
		if (Setting.Split(TEXT("="), &ModId, &Digest))
		{
			Policy.Selection.Archives.Add(Private::CanonicalModId(ModId), Digest.ToLower());
		}
	}
	Config.GetArray(ConfigSection, TEXT("GameplayReleases"), Settings, Mod::GameModIni());
	for (const FString& Setting : Settings)
	{
		TArray<FString> Fields;
		Setting.ParseIntoArray(Fields, TEXT("="), false);
		if (Fields.Num() == 3)
		{
			Policy.GameplayReleases.Add(Fields[0].ToLower(), {Fields[1], Fields[2].ToLower()});
		}
		else
		{
			Policy.GameplayReleases.Add(FString(), FGameplayRelease());
		}
	}
	bool bEnforcePackageAllowlist = false;
	if (Config.GetBool(ConfigSection, TEXT("bEnforcePackageAllowlist"), bEnforcePackageAllowlist, Mod::GameModIni()))
	{
		Policy.bEnforcePackageAllowlist = bEnforcePackageAllowlist;
	}
	Config.GetFloat(ConfigSection, TEXT("PreparationTimeoutSeconds"), Policy.PreparationTimeoutSeconds,
	                Mod::GameModIni());
	return Policy;
}
} // namespace

IModLoaderModule& IModLoaderModule::Get()
{
	return FModuleManager::LoadModuleChecked<IModLoaderModule>(TEXT("ModLoader"));
}

bool Private::IsGameProcess()
{
	return FPlatformProperties::RequiresCookedData() || (WITH_EDITOR && !GIsEditor);
}

void FModLoaderModule::StartupModule()
{
	CompletionTicker =
	    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FModLoaderModule::TickCompletions));
	if (IsRunningCommandlet())
	{
		return;
	}
	PreparationExitHandle = FCoreDelegates::OnEnginePreExit.AddRaw(this, &FModLoaderModule::ShutdownPreparation);
#if WITH_EDITOR && PLATFORM_WINDOWS
	if (!FPlatformProperties::RequiresCookedData())
	{
		Private::ConfigureEditorContentBackend();
	}
#endif
	if (Private::IsGameProcess())
	{
		StartupHandle = FCoreDelegates::OnPostEngineInit.AddRaw(this, &FModLoaderModule::LoadAtStartup);
		WorldTearDownHandle = FWorldDelegates::OnWorldBeginTearDown.AddRaw(this, &FModLoaderModule::BeginGameShutdown);
	}
#if WITH_EDITOR
	else
	{
		BeginPIEHandle = FEditorDelegates::BeginPIE.AddRaw(this, &FModLoaderModule::BeginPIE);
		PrePIEEndedHandle = FEditorDelegates::PrePIEEnded.AddRaw(this, &FModLoaderModule::PrePIEEnded);
		EndPIEHandle = FEditorDelegates::EndPIE.AddRaw(this, &FModLoaderModule::EndPIE);
		ShutdownPIEHandle = FEditorDelegates::ShutdownPIE.AddRaw(this, &FModLoaderModule::ShutdownPIE);
	}
#endif
}

void FModLoaderModule::ShutdownModule()
{
	FCoreDelegates::OnPostEngineInit.Remove(StartupHandle);
	FWorldDelegates::OnWorldBeginTearDown.Remove(WorldTearDownHandle);
#if WITH_EDITOR
	FEditorDelegates::BeginPIE.Remove(BeginPIEHandle);
	FEditorDelegates::PrePIEEnded.Remove(PrePIEEndedHandle);
	FEditorDelegates::EndPIE.Remove(EndPIEHandle);
	FEditorDelegates::ShutdownPIE.Remove(ShutdownPIEHandle);
#endif
	FTSTicker::RemoveTicker(CompletionTicker);
	FCoreDelegates::OnEnginePreExit.Remove(PreparationExitHandle);
	ShutdownPreparation();
	// Engine-owned mounts and shaders live until process exit.
	Mounted.Reset();
}

bool FModLoaderModule::SupportsDynamicReloading()
{
	return false;
}

TArray<FLoadResult> FModLoaderModule::GetStartupResults() const
{
	check(IsInGameThread());
	return StartupResults;
}

bool FModLoaderModule::HasCompletedStartup() const
{
	check(IsInGameThread());
	return bCompletedStartup;
}

TSharedRef<const FPackageSessionLease> FModLoaderModule::PinPackageSession()
{
	check(IsInGameThread());
	return SessionLease.ToSharedRef();
}

bool FModLoaderModule::IsPIEActive() const
{
#if WITH_EDITOR
	return ActivePIESession.Load() != 0;
#else
	return false;
#endif
}

#if WITH_EDITOR

bool FModLoaderModule::IsCurrentPIECompletion() const
{
	return DispatchingPIESession != 0 && DispatchingPIESession == ActivePIESession.Load();
}

TArray<FLoadResult> FModLoaderModule::GetPIEStartupResults() const
{
	return PIEStartupResults;
}

#endif

void FModLoaderModule::PublishCompletion(ELoadOrigin Origin, const FString& Path, TConstArrayView<FLoadResult> Results)
{
#if WITH_EDITOR
	const uint64 PIESession = ActivePIESession.Load();
#else
	constexpr uint64 PIESession = 0;
#endif
	// LIFETIME: Copy borrowed results into the deferred queue so the
	// Game Thread can deliver them outside the active load or callback.
	if (!IsInGameThread() || bLoading || bBroadcasting)
	{
		DeferredCompletions.Enqueue({Origin, Path, TArray<FLoadResult>(Results.GetData(), Results.Num()), PIESession});
		return;
	}
	DispatchCompletion(Origin, Path, Results, PIESession);
}

void FModLoaderModule::DispatchCompletion(ELoadOrigin Origin, const FString& Path, TConstArrayView<FLoadResult> Results,
                                          [[maybe_unused]] uint64 PIESession)
{
	TGuardValue<bool> Broadcasting(bBroadcasting, true);
#if WITH_EDITOR
	// A deferred callback can survive the session which queued it. Never
	// let a new GameInstance consume an earlier PIE run's completion.
	if (PIESession != 0 && PIESession != ActivePIESession.Load())
	{
		return;
	}
	TGuardValue<uint64> Session(DispatchingPIESession, PIESession);
#endif
	BroadcastLoadCompleted(Origin, Path, Results);
}

bool FModLoaderModule::TickCompletions(float)
{
#if WITH_EDITOR
	if (bPIECleanupQueued && GEditor && !GEditor->IsPlayingSessionInEditor())
	{
		CleanupPIE();
	}
#endif
	if (bLoading || bBroadcasting)
	{
		return true;
	}
	TickContentPreparation();
	// Keep the selected revisions stable until their ordered commit completes.
	if (!PendingContent)
	{
		ReleaseRemovedPackages();
		TickWatchedDirectory();
	}
	TArray<FDeferredCompletion> Pending;
	FDeferredCompletion Completion;
	while (Pending.Num() < MaxCompletionsPerTick && DeferredCompletions.Dequeue(Completion))
	{
		Pending.Add(MoveTemp(Completion));
	}
	for (const FDeferredCompletion& Item : Pending)
	{
		DispatchCompletion(Item.Origin, Item.Path, Item.Results, Item.PIESession);
	}
	return true;
}

void FModLoaderModule::NotifySessionEnding()
{
	CancelContentPreparation();
	DirectoryWatch.Stop();
	TGuardValue<bool> Loading(bLoading, true);
	for (TPair<FString, FMountedRecord>& Entry : Mounted)
	{
		NotifyBeforeUnload(Entry.Value);
	}
}

void FModLoaderModule::BeginGameShutdown(UWorld* World)
{
	if (IsEngineExitRequested() && World->IsGameWorld())
	{
		NotifySessionEnding();
	}
}

TArray<FLoadResult> FModLoaderModule::LoadLocalStartupPackages(const FString& Directory, const FLoadPolicy& Policy)
{
	IPlatformFile& Files = IPlatformFile::GetPlatformPhysical();
	if ((!Policy.Selection.Required.IsEmpty() || !Policy.Selection.Archives.IsEmpty() ||
	     !Policy.Selection.ExpectedArchives.IsEmpty()) &&
	    !Files.DirectoryExists(*Directory))
	{
		const TArray<FString> EmptyPaths;
		TArray<FLoadResult> Results = LoadBatch(Directory, Policy, &EmptyPaths, ELoadOrigin::Startup);
		if (!Results.IsEmpty())
		{
			return Results;
		}
	}
	bool bWatch = GConfig->GetBoolOrDefault(ConfigSection, TEXT("bWatchForChanges"), true, Mod::GameModIni());
#if PLATFORM_ANDROID || PLATFORM_IOS
	bWatch = bWatch && Files.DirectoryExists(*Directory);
#endif
	if (bWatch)
	{
		FLoadResult WatchResult;
		if (CanLoad(Policy, WatchResult))
		{
			WatchPolicy = Policy;
			DirectoryWatch.Start(Directory, Policy);
		}
	}
	return Files.DirectoryExists(*Directory) ? LoadBatch(Directory, Policy, nullptr, ELoadOrigin::Startup)
	                                         : TArray<FLoadResult>();
}

void FModLoaderModule::LoadAtStartup()
{
	const bool bHasSource = StartupPackageSource().IsBound();
	if (!bHasSource &&
	    (!GConfig || !GConfig->GetBoolOrDefault(ConfigSection, TEXT("bLoadAtStartup"), true, Mod::GameModIni())))
	{
		return;
	}
	DirectoryWatch.Stop();
	WatchExclusions.Reset();
	FLoadPolicy Policy = GConfig ? ReadStartupPolicy(*GConfig) : FLoadPolicy();
	const bool bScanLocal =
	    !bHasSource &&
	    GConfig->GetBoolOrDefault(TEXT("ModDistribution"), TEXT("bEnableLocalModPlacement"), true, Mod::GameModIni());
	TArray<FString> Paths;
	if (bHasSource)
	{
		TGuardValue<bool> Loading(bLoading, true);
		StartupPackageSource().Execute(Paths, Policy);
	}

	const FString Directory = Private::InstalledModDirectory();
	TArray<FLoadResult> Results;
	// Only an archive containing assets needs a cooked backend.
	if (bScanLocal)
	{
		Results = LoadLocalStartupPackages(Directory, Policy);
	}
	else
	{
		Results = LoadBatch(Directory, Policy, &Paths, ELoadOrigin::Startup);
	}
	if (!PendingContent && CanMountInCurrentSession())
	{
		CompleteStartup(Directory, Results);
	}
}

void FModLoaderModule::CompleteStartup(const FString& Directory, const TArray<FLoadResult>& Results)
{
	LogLoadResults(Results);
	StartupResults = Results;
	bCompletedStartup = true;
#if WITH_EDITOR
	if (IsPIEActive())
	{
		PIEStartupResults = Results;
	}
#endif
	PublishCompletion(ELoadOrigin::Startup, Directory, Results);
	if (bNeedsRestart && Private::IsGameProcess())
	{
		FPlatformMisc::RequestExitWithStatus(false, 1, TEXT("ModLoader"));
	}
}

void FModLoaderModule::LogLoadResults(TConstArrayView<FLoadResult> Results)
{
	for (const FLoadResult& Result : Results)
	{
		if (Result.IsSuccess())
		{
			UE_LOG(LogModLoader, Display, TEXT("Mounted mod %s %s with %d cooked packages."), *Result.Package.ModId,
			       *Result.Package.Version, Result.Package.PackageNames.Num());
		}
		else
		{
			UE_LOG(LogModLoader, Warning, TEXT("Mod load failed for '%s' (%d). %s"),
			       *FPaths::GetCleanFilename(Result.Path), static_cast<int32>(Result.Error), *Result.Detail);
		}
	}
}

#if WITH_EDITOR

void FModLoaderModule::BeginPIE(bool bSimulating)
{
	if (bSimulating || IsPIEActive() || bLoading || bBroadcasting)
	{
		return;
	}
	if (bNeedsRestart)
	{
		UE_LOG(LogModLoader, Error, TEXT("Restart the editor before loading mods in PIE."));
		return;
	}
	if (!CleanupPIE())
	{
		return;
	}
	ActivePIESession.Store(++LastPIESession);
	LoadAtStartup();
}

void FModLoaderModule::EndPIE(bool)
{
	if (ActivePIESession.Exchange(0) != 0)
	{
		CancelContentPreparation();
		DirectoryWatch.Stop();
		PIEStartupResults.Reset();
		StartupResults.Reset();
		bCompletedStartup = false;
		bPIECleanupQueued = true;
	}
}

void FModLoaderModule::PrePIEEnded(bool)
{
	if (IsPIEActive())
	{
		NotifySessionEnding();
	}
}

void FModLoaderModule::ShutdownPIE(bool)
{
	if (bPIECleanupQueued)
	{
		CleanupPIE();
	}
}

bool FModLoaderModule::CleanupPIE()
{
	if (bNeedsRestart)
	{
		bPIECleanupQueued = false;
		return false;
	}
	if (bLoading || bBroadcasting)
	{
		return false;
	}
	for (const auto& [ModId, Record] : Mounted)
	{
		if (Record.Lease && !Record.Lease.IsUnique())
		{
			return false;
		}
	}
	bPIECleanupQueued = false;
	if (Mounted.IsEmpty())
	{
		return true;
	}
	TGuardValue<bool> Loading(bLoading, true);
	TArray<FName> PackageNames;
	for (TPair<FString, FMountedRecord>& Entry : Mounted)
	{
		NotifyBeforeUnload(Entry.Value);
		PackageNames.Append(Entry.Value.Package.PackageNames);
	}
	FString Reason;
	if (!Private::ReleaseModPackages(PackageNames, Reason))
	{
		UE_LOG(LogModLoader, Error, TEXT("Could not unload PIE mods. %s"), *Reason);
		return false;
	}
	for (auto Entry = Mounted.CreateIterator(); Entry; ++Entry)
	{
		if (Unmount(Entry.Value()))
		{
			Entry.RemoveCurrent();
		}
	}
	return !bNeedsRestart;
}

#endif

#if WITH_EDITOR
namespace Private
{
bool IsPIEActive()
{
	return static_cast<FModLoaderModule&>(IModLoaderModule::Get()).IsPIEActive();
}

bool IsCurrentPIECompletion()
{
	return static_cast<FModLoaderModule&>(IModLoaderModule::Get()).IsCurrentPIECompletion();
}

TArray<FLoadResult> GetPIEStartupResults()
{
	return static_cast<FModLoaderModule&>(IModLoaderModule::Get()).GetPIEStartupResults();
}
} // namespace Private
#endif
} // namespace Mod::Loader

IMPLEMENT_MODULE(Mod::Loader::FModLoaderModule, ModLoader);
