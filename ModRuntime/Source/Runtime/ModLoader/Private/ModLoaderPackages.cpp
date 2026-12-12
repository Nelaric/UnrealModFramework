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
constexpr int32 MaxCandidates = 128;

/** @brief Validates GUID version pins and delegates archive and host policy
 * checks.
 * @details Archive validation accepts legacy digest pins. Pass it the
 * remaining pins without changing the selection used for preparation or
 * resolution.
 * @failure Returns false and records InvalidPolicy before opening any
 * archive.
 */
bool ValidateLoadPolicy(const FLoadPolicy& Policy, FLoadResult& Result)
{
	const auto& Pins = Policy.Selection.Archives;
	if (Pins.Num() > MaxCandidates)
	{
		return Fail(Result, ELoadError::InvalidPolicy, TEXT("The package selection exceeds the configured limit."));
	}
	TOptional<FLoadPolicy> LegacyPolicy;
	for (const auto& [Id, Revision] : Pins)
	{
		if (!Revision.Contains(TEXT(".")))
		{
			continue;
		}
		FGuid Guid;
		if (!Private::ParseModGuid(Id, Guid) ||
		    !Id.Equals(Guid.ToString(EGuidFormats::Digits).ToLower(), ESearchCase::CaseSensitive) ||
		    !FVersionRange{}.Contains(Revision))
		{
			return Fail(Result, ELoadError::InvalidPolicy,
			            TEXT("A version pin requires a canonical GUID and version."));
		}
		if (!LegacyPolicy)
		{
			LegacyPolicy.Emplace(Policy);
		}
		LegacyPolicy->Selection.Archives.Remove(Id);
	}
	return Private::ValidatePolicy(LegacyPolicy ? *LegacyPolicy : Policy, Result);
}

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
		const bool bExcluded = !Result.Package.ModId.IsEmpty() && !Result.Package.MatchesSelection(Selection);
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

TArray<FLoadResult> FModLoaderModule::LoadPackageSet(const TArray<FString>& Paths, const FLoadPolicy& Policy)
{
	const FString Source;
	TArray<FLoadResult> Results = LoadBatch(Source, Policy, &Paths);
	PublishCompletion(ELoadOrigin::Manual, Source, Results);
	return Results;
}

bool FModLoaderModule::RequestUnload(const FString& ModId, FString& Error)
{
	const FString Id = Private::CanonicalModId(ModId);
	Error.Reset();
	if (!IsInGameThread())
	{
		Error = TEXT("Request Mod unload on the game thread.");
		return false;
	}
	if (bLoading || bBroadcasting)
	{
		Error = TEXT("A Mod load, unload or completion callback is in progress.");
		return false;
	}
	if (bNeedsRestart || !CanMountInCurrentSession() || IsEngineExitRequested())
	{
		Error = TEXT("The current session cannot unload Mods.");
		return false;
	}
	FMountedRecord* Record = Mounted.Find(Id);
	if (!Record)
	{
		Error = Id + TEXT(": no mounted package.");
		return false;
	}
	if (Record->IsAvailableForSessions() && HasRequiredConsumer(Id, Error))
	{
		return false;
	}

	Record->bSourceRemoved = true;
	if (!DirectoryWatch.GetDirectory().IsEmpty())
	{
		WatchExclusions.Add(Id);
	}
	if (HasActiveLeases(*Record))
	{
		// The ticker completes this request after the final lease drains.
		return true;
	}
	TGuardValue<bool> Loading(bLoading, true);
	NotifyBeforeUnload(*Record);
	return ReleaseWithdrawnPackage(Id, Error);
}

TArray<FLoadResult> FModLoaderModule::LoadDirectory(const FString& Directory, const FLoadPolicy& Policy)
{
	const FString Path = FPaths::ConvertRelativePathToFull(Directory);
	TArray<FLoadResult> Results = LoadBatch(Path, Policy, nullptr);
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

TArray<FLoadResult> FModLoaderModule::LoadBatch(const FString& Directory, const FLoadPolicy& Policy,
                                                const TArray<FString>* ExplicitPaths, bool bStartup)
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
	if (ExplicitPaths)
	{
		if (ExplicitPaths->Num() > MaxCandidates)
		{
			Fail(ScanResult, ELoadError::LimitExceeded, TEXT("The package set exceeds the candidate limit."));
			return {MoveTemp(ScanResult)};
		}
		Paths.Reserve(ExplicitPaths->Num());
		for (const FString& Path : *ExplicitPaths)
		{
			Paths.Add(FPaths::ConvertRelativePathToFull(Path));
		}
	}
	else
	{
		if (!Private::FindArchives({Deadline}, Paths, ScanResult))
		{
			return {MoveTemp(ScanResult)};
		}
		if (bStartup)
		{
			DirectoryWatch.RecordStartupPaths(Paths);
		}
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
#if PLATFORM_IOS || PLATFORM_ANDROID
	// Mobile hosts admit cooked content only, including when a legacy archive is supplied manually.
	if (Package.bDeclaresNative || Package.HasNativeExtension())
	{
		return Fail(Result, ELoadError::Incompatible, TEXT("Mobile hosts cannot load external native Mod code."));
	}
#endif
	// INVARIANT: A live GameInstance lease freezes the set of extension
	// packages. Revisit new packages once the last session ends.
	if (Package.Extensions.bDeclared && !SessionLease.IsUnique() && !Mounted.Contains(Package.ModId))
	{
		bRescanWhenSessionEnds = true;
		return Fail(Result, ELoadError::Busy, TEXT("Extension package changes take effect in the next session."));
	}
	if (!Package.MatchesSelection(Policy.Selection))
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
	if (const int32* Priority = Policy.Selection.PreferredOrder.Find(Package.ModId))
	{
		Package.LoadRank = *Priority;
	}
	if (Package.Guid.IsValid())
	{
		// A v6 release spans all target payloads of the published GUID and version.
		const FString ReleaseId = Package.ModId + TEXT("-") + Package.Version;
		Package.GameplayRelease = {ReleaseId, ReleaseId};
	}
	else
	{
		const auto* Release = Policy.GameplayReleases.Find(Package.ArchiveSha256);
		Package.GameplayRelease = Release ? *Release : FGameplayRelease{Package.ArchiveSha256, Package.ArchiveSha256};
	}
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
	else
	{
		for (const auto* Load : NewMounts)
		{
			WatchExclusions.Remove(Load->Result.Package.ModId);
		}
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
		if (Existing && Existing->IsAvailableForSessions() && Existing->Package.IsSameRevision(Result.Package))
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
			if (Load.Prepared.bSkipped || Mounted.Contains(Result.Package.ModId) ||
			    WatchExclusions.Contains(Result.Package.ModId))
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

bool FModLoaderModule::HasRequiredConsumer(const FString& ModId, FString& Error) const
{
	for (const auto& [Id, Record] : Mounted)
	{
		if (!Record.IsAvailableForSessions())
		{
			continue;
		}
		const auto& Extensions = Record.Package.Extensions;
		const bool bNeedsPackage = Extensions.Mods.ContainsByPredicate(
		    [&ModId](const FModDependency& Need) { return Need.bRequired && Need.ModId == ModId; });
		const bool bNeedsService = Extensions.Services.ContainsByPredicate(
		    [&ModId](const FServiceDependency& Need) { return Need.bRequired && Need.Provider == ModId; });
		if (bNeedsPackage || bNeedsService)
		{
			Error = ModId + TEXT(": still required by ") + Id;
			return true;
		}
	}
	return false;
}

bool FModLoaderModule::HasActiveLeases(const FMountedRecord& Record) const
{
	return (Record.Lease && !Record.Lease.IsUnique()) ||
	       (Record.Package.Extensions.bDeclared && !SessionLease.IsUnique());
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
				if (HasActiveLeases(*Record))
				{
					UE_LOG(LogModLoader, Display, TEXT("Mod %s remains mounted until active leases end."), *Entry.Key);
				}
			}
		}
	}
	ReleaseRemovedPackages();
}

bool FModLoaderModule::ReleaseWithdrawnPackage(const FString& ModId, FString& Error)
{
	FMountedRecord& Record = Mounted.FindChecked(ModId);
	if (!Private::ReleaseModPackages(Record.Package.PackageNames, Error))
	{
		// Preserve the notification fence and avoid attempting garbage collection every tick.
		Record.bSourceRemoved = false;
		return false;
	}
	if (!Unmount(Record))
	{
		Error = ModId + TEXT(": the engine could not unmount this package. Restart is required.");
		return false;
	}
	Mounted.Remove(ModId);
	if (!DirectoryWatch.GetDirectory().IsEmpty())
	{
		DirectoryWatch.RequestRescan();
	}
	return true;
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
		if (Record.bSourceRemoved && !HasActiveLeases(Record))
		{
			NotifyBeforeUnload(Record);
			Unloading.Add(ModId);
		}
	}
	for (const FString& ModId : Unloading)
	{
		FString Reason;
		if (!ReleaseWithdrawnPackage(ModId, Reason))
		{
			UE_LOG(LogModLoader, Warning, TEXT("Mod %s is still mounted. %s"), *ModId, *Reason);
			if (bNeedsRestart)
			{
				break;
			}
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
	return ValidateLoadPolicy(Policy, Result);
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
		if (!Existing->IsAvailableForSessions())
		{
			Fail(Result, ELoadError::Busy, TEXT("This mod is awaiting unload."));
		}
		else if (Existing->Package.IsSameRevision(Result.Package))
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

FGuid Private::FindMountedGuid(const FString& ModId)
{
	const auto& Loader = static_cast<const FModLoaderModule&>(IModLoaderModule::Get());
	const auto* Record = Loader.Mounted.Find(ModId);
	return Record ? Record->Package.Guid : FGuid();
}
} // namespace Mod::Loader
