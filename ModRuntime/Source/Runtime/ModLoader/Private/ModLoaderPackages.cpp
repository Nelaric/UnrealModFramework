// Copyright (c) 2026 Nelaric Contributors
// Loads archives, commits dependency-ordered mounts and releases removed sources.
#include "ModLoaderModule.h"

#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/PlatformTime.h"
#include "Misc/Paths.h"
#include "ModLoaderSession.h"
#include "Templates/UnrealTemplate.h"

namespace Mod::Loader
{
namespace
{
using Private::Fail;
using Private::FPackageLoad;
using Private::FPreparedPackage;
using Private::PrepareArchive;

TArray<FLoadResult> TakeLoadResults(TArrayView<FPackageLoad> Loads)
{
	TArray<FLoadResult> Results;
	Results.Reserve(Loads.Num());
	for (auto& Load : Loads)
	{
		Results.Add(MoveTemp(Load.Result));
	}
	return Results;
}

FString FindAdmissionFailure(TConstArrayView<FPackageLoad> Loads, const FPackageSelection& Selection)
{
	for (const auto& Load : Loads)
	{
		const auto& Result = Load.Result;
		const bool bExcluded =
		    !Result.Package.ModId.IsEmpty() && !Private::IsArchiveSelected(Result.Package, Selection);
		if (!Result.IsSuccess() && Result.Error != ELoadError::NotSelected && Result.Error != ELoadError::Busy &&
		    Result.Package.Extensions.bDeclared && !bExcluded)
		{
			return TEXT("Extension archive rejected: ") + FPaths::GetCleanFilename(Result.Path) + TEXT(": ") +
			       Result.Detail;
		}
	}
	return {};
}
} // namespace

FLoadResult FModLoaderModule::LoadPackage(const FString& Path, const FLoadPolicy& Policy)
{
	FLoadResult Result = LoadPackageImpl(Path, Policy);
	PublishCompletion(ELoadOrigin::Manual, Result.Path, MakeArrayView(&Result, 1));
	return Result;
}

TArray<FLoadResult> FModLoaderModule::LoadDirectory(const FString& Directory, const FLoadPolicy& Policy)
{
	const FString Path = FPaths::ConvertRelativePathToFull(Directory);
	TArray<FLoadResult> Results = LoadDirectoryImpl(Path, Policy);
	PublishCompletion(ELoadOrigin::Manual, Path, Results);
	return Results;
}

TArray<FMountedPackage> FModLoaderModule::GetMountedPackages() const
{
	TArray<FMountedPackage> Result;
	if (IsInGameThread())
	{
		Result.Reserve(Mounted.Num());
		for (const TPair<FString, FMountedRecord>& Entry : Mounted)
		{
			if (Entry.Value.IsAvailableForSessions())
			{
				Result.Add(Entry.Value.Package);
			}
		}
		Result.Sort([](const FMountedPackage& Left, const FMountedPackage& Right) { return Left.ModId < Right.ModId; });
	}
	return Result;
}

TSharedPtr<const FMountedPackage> FModLoaderModule::PinMountedPackage(const FString& ModId)
{
	check(IsInGameThread());
	auto* Record = Mounted.Find(ModId);
	if (!Record || !Record->IsAvailableForSessions())
	{
		return nullptr;
	}
	if (!Record->Lease)
	{
		Record->Lease = MakeShared<FMountedPackage>(Record->Package);
	}
	return Record->Lease;
}

bool FModLoaderModule::IsRestartRequired() const
{
	check(IsInGameThread());
	return bNeedsRestart;
}

void FModLoaderModule::RequireRestart(const FString& Reason)
{
	check(IsInGameThread());
	if (!bNeedsRestart)
	{
		UE_LOG(LogModLoader, Error, TEXT("Mod runtime requires restart: %s"), *Reason);
	}
	bNeedsRestart = true;
}

FLoadResult FModLoaderModule::LoadPackageImpl(const FString& Path, const FLoadPolicy& Policy)
{
	FPackageLoad Load;
	Load.Result.Path = FPaths::ConvertRelativePathToFull(Path);
	if (!CanLoad(Policy, Load.Result))
	{
		return MoveTemp(Load.Result);
	}

	TGuardValue<bool> Loading(bLoading, true);
	const double Deadline = FPlatformTime::Seconds() + Policy.PreparationTimeoutSeconds;
	if (!PrepareArchive(Policy, {Deadline}, Load.Result, Load.Prepared))
	{
		return MoveTemp(Load.Result);
	}
	if (FPlatformTime::Seconds() >= Deadline)
	{
		Fail(Load.Result, ELoadError::TimedOut, TEXT("Mod package preparation timed out."));
	}
	else
	{
		CommitPackages(MakeArrayView(&Load, 1), Policy);
	}
	return MoveTemp(Load.Result);
}

TArray<FLoadResult> FModLoaderModule::LoadDirectoryImpl(const FString& Directory, const FLoadPolicy& Policy,
                                                        bool bStartup)
{
	FLoadResult ScanResult;
	ScanResult.Path = Directory;
	if (!CanLoad(Policy, ScanResult))
	{
		return {MoveTemp(ScanResult)};
	}
	TGuardValue<bool> Loading(bLoading, true);
	TArray<FString> Paths;
	const double Deadline = FPlatformTime::Seconds() + Policy.PreparationTimeoutSeconds;
	if (!Private::FindArchives({Deadline}, Paths, ScanResult))
	{
		return {MoveTemp(ScanResult)};
	}
	if (bStartup)
	{
		DirectoryWatch.RecordStartupPaths(Paths);
	}

	TArray<FPackageLoad> Loads;
	Loads.Reserve(Paths.Num());
	for (FString& Path : Paths)
	{
		auto& Load = Loads.AddDefaulted_GetRef();
		Load.Result.Path = MoveTemp(Path);
		if (FPlatformTime::Seconds() >= Deadline)
		{
			Fail(Load.Result, ELoadError::TimedOut, TEXT("Mod package preparation timed out."));
		}
		else
		{
			PrepareArchive(Policy, {Deadline}, Load.Result, Load.Prepared);
		}
	}

	if (FPlatformTime::Seconds() >= Deadline)
	{
		for (auto& Load : Loads)
		{
			if (Load.Result.IsSuccess())
			{
				Fail(Load.Result, ELoadError::TimedOut,
				     TEXT("The scan timed out before the package set could be resolved."));
			}
		}
		return TakeLoadResults(Loads);
	}

	FString PlanError = CommitPackages(Loads, Policy);
	TArray<FLoadResult> Results = TakeLoadResults(Loads);
	if (!PlanError.IsEmpty())
	{
		FLoadResult& Plan = Results.AddDefaulted_GetRef();
		Plan.Path = Directory;
		Fail(Plan, ELoadError::PlanRejected, MoveTemp(PlanError));
	}
	return Results;
}

bool FModLoaderModule::AdmitPackage(const FLoadPolicy& Policy, FLoadResult& Result)
{
	FMountedPackage& Package = Result.Package;
	// INVARIANT: A live GameInstance lease freezes the set of extension
	// packages. Revisit new packages once the last session ends.
	if (Package.Extensions.bDeclared && !SessionLease.IsUnique() && !Mounted.Contains(Package.ModId))
	{
		bRescanWhenSessionEnds = true;
		return Fail(Result, ELoadError::Busy, TEXT("Extension package changes take effect in the next session."));
	}
	if (!Private::IsArchiveSelected(Package, Policy.Selection))
	{
		return Fail(Result, ELoadError::NotSelected, TEXT("The host did not select this archive."));
	}
	const bool bUsePublishedCapabilities = Policy.Grants.IsEmpty();
	if (!bUsePublishedCapabilities)
	{
		const auto* Grants = Policy.Grants.Find(Package.ModId);
		TArray<FName> RequiredGrants = Package.Extensions.RequiredGrants.Array();
		for (const FServiceOffer& Offer : Package.Extensions.Provides)
		{
			if (!Offer.Permission.IsNone())
			{
				RequiredGrants.AddUnique(Offer.Permission);
			}
		}
		RequiredGrants.Sort(FNameLexicalLess());
		for (const FName Grant : RequiredGrants)
		{
			if (!Grants || !Grants->Contains(Grant))
			{
				return Fail(Result, ELoadError::Untrusted, TEXT("Missing host grant: ") + Grant.ToString());
			}
		}
	}
	if (!Package.Extensions.Contracts.IsEmpty() || !Package.Extensions.Provides.IsEmpty())
	{
		FString Error;
		if (!ValidateExtensions().IsBound() || !ValidateExtensions().Execute(Package, Error))
		{
			return Fail(Result, ELoadError::Incompatible,
			            Error.IsEmpty() ? TEXT("No host extension catalog is available.") : MoveTemp(Error));
		}
	}
	Package.GrantedCapabilities = Policy.Grants.FindRef(Package.ModId);
	Package.bUsePublishedCapabilities = bUsePublishedCapabilities;
	Package.bRequiredByHost = Policy.Selection.Required.Contains(Package.ModId);
	const auto* Release = Policy.GameplayReleases.Find(Package.ArchiveSha256);
	Package.GameplayRelease = Release ? *Release : FGameplayRelease{Package.ArchiveSha256, Package.ArchiveSha256};
	return true;
}

FString FModLoaderModule::CommitPackages(TArrayView<FPackageLoad> Loads, const FLoadPolicy& Policy)
{
	// A candidate from an existing mount has no archive to commit.
	struct FCandidate
	{
		const FMountedPackage* Package;
		FPackageLoad* PendingLoad = nullptr;
	};
	TArray<FCandidate> Candidates;
	Candidates.Reserve(Mounted.Num() + Loads.Num());
	for (const auto& [ModId, Record] : Mounted)
	{
		if (Record.IsAvailableForSessions())
		{
			Candidates.Add({&Record.Package});
		}
	}
	for (auto& Load : Loads)
	{
		if (Load.Result.IsSuccess() && AdmitPackage(Policy, Load.Result))
		{
			Candidates.Add({&Load.Result.Package, &Load});
		}
	}

	FString PlanError = FindAdmissionFailure(Loads, Policy.Selection);
	TArray<int32> Order;
	bool bPlanAccepted = false;
	if (PlanError.IsEmpty())
	{
		TArray<const FMountedPackage*> Packages;
		Packages.Reserve(Candidates.Num());
		for (const auto& Candidate : Candidates)
		{
			Packages.Add(Candidate.Package);
		}
		bPlanAccepted = ResolvePackageOrder(Packages, Policy.Selection, Order, PlanError);
	}
	if (!bPlanAccepted)
	{
		for (auto& Load : Loads)
		{
			if (Load.Result.IsSuccess())
			{
				Fail(Load.Result, ELoadError::PlanRejected, PlanError);
			}
		}
		return PlanError;
	}

	TArray<FPackageLoad*> MountOrder;
	MountOrder.Reserve(Order.Num());
	for (const int32 Index : Order)
	{
		if (auto* Load = Candidates[Index].PendingLoad)
		{
			MountOrder.Add(Load);
		}
	}
	return MountInDependencyOrder(MountOrder, Loads);
}

FString FModLoaderModule::MountInDependencyOrder(TConstArrayView<FPackageLoad*> MountOrder,
                                                 TArrayView<FPackageLoad> Loads)
{
	FString PlanError;
	TSet<const FPackageLoad*> Committed;
	TArray<FPackageLoad*> NewMounts;
	for (auto* Load : MountOrder)
	{
		FLoadResult& Result = Load->Result;
		if (!PlanError.IsEmpty())
		{
			Fail(Result, ELoadError::PlanRejected, PlanError);
			continue;
		}
		Commit(Load->Prepared, Result);
		if (!Result.IsSuccess())
		{
			PlanError = Result.Package.ModId + TEXT(": ") + Result.Detail;
			continue;
		}
		Committed.Add(Load);
		if (!Result.bAlreadyMounted)
		{
			NewMounts.Add(Load);
		}
	}
	if (!PlanError.IsEmpty())
	{
		RollBackMounts(NewMounts, PlanError);
	}

	// The plan keeps one candidate per Mod ID. Report redundant archives
	// as already mounted only if that archive is still resident.
	for (auto& Load : Loads)
	{
		FLoadResult& Result = Load.Result;
		if (!Result.IsSuccess() || Committed.Contains(&Load))
		{
			continue;
		}
		const auto* Existing = Mounted.Find(Result.Package.ModId);
		if (Existing && Existing->Package.ArchiveSha256 == Result.Package.ArchiveSha256)
		{
			Result.Package = Existing->Package;
			Result.bAlreadyMounted = true;
		}
		else
		{
			Fail(Result, ELoadError::PlanRejected, PlanError);
		}
	}
	return PlanError;
}

void FModLoaderModule::RollBackMounts(TConstArrayView<FPackageLoad*> NewMounts, const FString& PlanError)
{
	for (int32 Index = NewMounts.Num() - 1; Index >= 0; --Index)
	{
		FLoadResult& Result = NewMounts[Index]->Result;
		const FString& ModId = Result.Package.ModId;
		auto& Record = Mounted.FindChecked(ModId);
		Record.bSourceRemoved = true;
		FString ReleaseError;
		if (!bNeedsRestart && Private::ReleaseModPackages(Record.Package.PackageNames, ReleaseError) && Unmount(Record))
		{
			Mounted.Remove(ModId);
		}
		else if (!bNeedsRestart)
		{
			RequireRestart(ReleaseError);
		}
		Fail(Result, bNeedsRestart ? ELoadError::RestartRequired : ELoadError::PlanRejected, PlanError);
	}
}

void FModLoaderModule::TickWatchedDirectory()
{
	if (bNeedsRestart)
	{
		DirectoryWatch.Stop();
		return;
	}
	if (bRescanWhenSessionEnds && SessionLease.IsUnique())
	{
		bRescanWhenSessionEnds = false;
		DirectoryWatch.RequestRescan();
	}
	Private::FWatchedChanges Changes = DirectoryWatch.Tick(
	    [this]
	    {
		    TMap<FString, FString> Sources;
		    for (const TPair<FString, FMountedRecord>& Entry : Mounted)
		    {
			    Sources.Add(Entry.Key, Entry.Value.SourcePath);
		    }
		    return Sources;
	    });
	TArray<FLoadResult> Results;
	{
		TGuardValue<bool> Loading(bLoading, true);
		UnloadRemovedSources(Changes.RemovedSources);
		TArray<FPackageLoad> Loads;
		for (auto& Load : Changes.Packages)
		{
			if (DirectoryWatch.GetDirectory().IsEmpty())
			{
				break;
			}
			const FLoadResult& Result = Load.Result;
			if (Load.Prepared.bSkipped || Mounted.Contains(Result.Package.ModId))
			{
				UE_LOG(LogModLoader, Verbose, TEXT("Skipped watched package '%s' for mounted mod %s."),
				       *FPaths::GetCleanFilename(Result.Path), *Result.Package.ModId);
				continue;
			}
			Loads.Add(MoveTemp(Load));
		}
		if (!Loads.IsEmpty())
		{
			CommitPackages(Loads, WatchPolicy);
			Results = TakeLoadResults(Loads);
		}
	}
	if (!Results.IsEmpty())
	{
		LogLoadResults(Results);
		const FString Directory = DirectoryWatch.GetDirectory();
		PublishCompletion(ELoadOrigin::DirectoryWatch, Directory, Results);
	}
}

void FModLoaderModule::NotifyBeforeUnload(FMountedRecord& Record)
{
	if (!Record.bUnloadNotified)
	{
		Record.bUnloadNotified = true;
		BroadcastBeforeUnload(Record.Package);
	}
}

bool FModLoaderModule::Unmount(FMountedRecord& Record)
{
	if (Private::UnmountPackage(Record.Package, Record.Resources))
	{
		UE_LOG(LogModLoader, Display, TEXT("Unmounted mod %s %s."), *Record.Package.ModId, *Record.Package.Version);
		return true;
	}
	bNeedsRestart = true;
	UE_LOG(LogModLoader, Error, TEXT("Could not unmount mod %s. Restart before loading more mods."),
	       *Record.Package.ModId);
	return false;
}

void FModLoaderModule::UnloadRemovedSources(const TMap<FString, FString>& RemovedSources)
{
	IPlatformFile& Files = IPlatformFile::GetPlatformPhysical();
	for (const TPair<FString, FString>& Entry : RemovedSources)
	{
		FMountedRecord* Record = Mounted.Find(Entry.Key);
		if (Record && FPaths::IsSamePath(Record->SourcePath, Entry.Value) && !Files.FileExists(*Entry.Value))
		{
			if (!Record->bSourceRemoved)
			{
				Record->bSourceRemoved = true;
				if (Record->Lease && !Record->Lease.IsUnique())
				{
					UE_LOG(LogModLoader, Display, TEXT("Mod %s remains mounted until active World leases end."),
					       *Entry.Key);
				}
			}
		}
	}
	ReleaseRemovedPackages();
}

void FModLoaderModule::ReleaseRemovedPackages()
{
	if (bNeedsRestart)
	{
		return;
	}
	TGuardValue<bool> Loading(bLoading, true);
	TArray<FString> Unloading;
	for (auto& [ModId, Record] : Mounted)
	{
		// LIFETIME: Every active World must release its package lease
		// before unload notification and engine release can begin.
		if (Record.bSourceRemoved && (!Record.Lease || Record.Lease.IsUnique()))
		{
			NotifyBeforeUnload(Record);
			Unloading.Add(ModId);
		}
	}
	for (const FString& ModId : Unloading)
	{
		FMountedRecord& Record = Mounted.FindChecked(ModId);
		FString Reason;
		if (!Private::ReleaseModPackages(Record.Package.PackageNames, Reason))
		{
			UE_LOG(LogModLoader, Warning, TEXT("Mod %s is still mounted. %s"), *ModId, *Reason);
			Record.bSourceRemoved = false;
		}
		else if (Unmount(Record))
		{
			Mounted.Remove(ModId);
			DirectoryWatch.RequestRescan();
		}
	}
}

bool FModLoaderModule::CanMountInCurrentSession() const
{
	return !IsRunningCommandlet() && (Private::IsGameProcess() || IsPIEActive());
}

bool FModLoaderModule::CanLoad(const FLoadPolicy& Policy, FLoadResult& Result) const
{
	if (!IsInGameThread())
	{
		return Fail(Result, ELoadError::WrongThread, TEXT("Call the mod loader on the game thread."));
	}
	if (bLoading)
	{
		return Fail(Result, ELoadError::Busy, TEXT("A mod load is already in progress."));
	}
	if (bNeedsRestart)
	{
		return Fail(Result, ELoadError::RestartRequired, TEXT("Restart the game before mounting more mods."));
	}
	if (!CanMountInCurrentSession())
	{
		return Fail(Result, ELoadError::BackendUnavailable,
		            TEXT("Mod loading requires a game process or an active PIE session."));
	}
	return Private::ValidatePolicy(Policy, Result);
}

void FModLoaderModule::Commit(const FPreparedPackage& Prepared, FLoadResult& Result)
{
	if (bNeedsRestart)
	{
		Fail(Result, ELoadError::RestartRequired, TEXT("Restart the game before mounting more mods."));
		return;
	}
	if (const FMountedRecord* Existing = Mounted.Find(Result.Package.ModId))
	{
		if (Existing->bUnloadNotified)
		{
			Fail(Result, ELoadError::Busy, TEXT("This mod is awaiting unload."));
		}
		else if (Existing->Package.ArchiveSha256 == Result.Package.ArchiveSha256)
		{
			Result.Package = Existing->Package;
			Result.bAlreadyMounted = true;
		}
		else
		{
			Fail(Result, ELoadError::Conflict, TEXT("A different archive with this mod ID is already mounted."));
		}
		return;
	}
	// Host callbacks during admission can end PIE before the mount is committed.
	if (!CanMountInCurrentSession())
	{
		Fail(Result, ELoadError::BackendUnavailable, TEXT("The PIE session ended before the mod could mount."));
		return;
	}
	FMountedRecord Record;
	if (Private::MountPrepared(Prepared, Result, Record.Resources))
	{
		Record.Package = Result.Package;
		Record.SourcePath = Result.Path;
		Mounted.Add(Result.Package.ModId, MoveTemp(Record));
	}
	else if (Result.Error == ELoadError::RestartRequired)
	{
		bNeedsRestart = true;
	}
}
} // namespace Mod::Loader
