// Copyright (c) 2026 Nelaric Contributors
// Loads archives, commits dependency-ordered mounts and releases removed sources.
#include "ModLoaderModule.h"

#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/PlatformTime.h"
#include "Misc/Paths.h"
#include "ModLoaderSession.h"
#include "Serialization/Archive.h"
#include "Serialization/MemoryReader.h"
#include "Templates/UniquePtr.h"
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

bool HasArchiveError(const FArchive& Archive)
{
	return Archive.IsError() || Archive.IsCriticalError();
}

/** @brief Exposes only the borrowed range [Start, End) to synchronous
 * package preparation.
 */
class FBorrowedArchiveHandle final : public IFileHandle
{
public:
	/// Keep the first I/O failure separate from the package parser's diagnostics.
	struct FFailure
	{
		ELoadError Error = ELoadError::InputUnavailable;
		FString Detail;
	};

	FBorrowedArchiveHandle(FArchive& InReader, int64 InStart, int64 InEnd, FFailure& InFailure)
	    : Reader(InReader), Start(InStart), End(InEnd), Failure(InFailure)
	{
	}

	int64 Size() override
	{
		return End - Start;
	}

	int64 Tell() override
	{
		const int64 Position = Reader.Tell();
		return Position >= Start && Position <= End ? Position - Start : INDEX_NONE;
	}

	bool Seek(int64 Position) override
	{
		if (Position < 0 || Position > Size())
		{
			return Reject(TEXT("The requested seek is outside the package input."));
		}
		Reader.Seek(Start + Position);
		if (Tell() != Position || HasArchiveError(Reader))
		{
			return Reject(TEXT("The package input could not seek to the requested position."));
		}
		return true;
	}

	bool SeekFromEnd(int64 Offset) override
	{
		if (Offset > 0)
		{
			return Reject(TEXT("The requested seek is past the end of the package input."));
		}
		return Seek(Size() + Offset);
	}

	bool Read(uint8* Destination, int64 BytesToRead) override
	{
		const int64 Position = Tell();
		if (Position < 0 || HasArchiveError(Reader) || BytesToRead < 0 || BytesToRead > Size() - Position ||
		    (BytesToRead > 0 && !Destination))
		{
			return Reject(TEXT("Invalid buffer or read outside the package input."));
		}
		if (BytesToRead == 0)
		{
			return true;
		}
		const int64 MaxRead = Reader.GetMaxSerializeSize();
		if (MaxRead > 0 && BytesToRead > MaxRead)
		{
			return Reject(TEXT("The package read exceeds the reader's serialization limit."),
			              ELoadError::LimitExceeded);
		}
		Reader.Serialize(Destination, BytesToRead);
		if (Tell() != Position + BytesToRead || HasArchiveError(Reader))
		{
			return Reject(TEXT("The package reader failed or returned a short read."));
		}
		return true;
	}

	bool ReadAt(uint8* Destination, int64 BytesToRead, int64 Offset) override
	{
		const int64 Saved = Tell();
		if (Saved < 0)
		{
			return Reject(TEXT("Invalid package reader position before a random read."));
		}
		const bool bRead = Seek(Offset) && Read(Destination, BytesToRead);
		return Seek(Saved) && bRead;
	}

	bool Write(const uint8*, int64) override
	{
		return false;
	}

	bool Flush(bool) override
	{
		return false;
	}

	bool Truncate(int64) override
	{
		return false;
	}

private:
	bool Reject(const TCHAR* Detail, ELoadError Error = ELoadError::InputUnavailable)
	{
		if (Failure.Detail.IsEmpty())
		{
			Failure.Error = Error;
			Failure.Detail = Detail;
		}
		return false;
	}

	FArchive& Reader;
	const int64 Start;
	const int64 End;
	FFailure& Failure;
};

bool PrepareBorrowedArchive(FArchive& Archive, const FLoadPolicy& Policy, Private::FPreparationBudget Budget,
                            FPackageLoad& Load)
{
	if (!Archive.IsLoading() || Archive.IsSaving() || HasArchiveError(Archive))
	{
		return Fail(Load.Result, ELoadError::InputUnavailable, TEXT("A readable package archive is required."));
	}
	const int64 Start = Archive.Tell();
	const int64 End = Archive.TotalSize();
	if (Start < 0 || End < Start || HasArchiveError(Archive))
	{
		return Fail(Load.Result, ELoadError::InputUnavailable, TEXT("Invalid package reader position or size."));
	}
	if (End == Start)
	{
		return Fail(Load.Result, ELoadError::InvalidArchive, TEXT("The package input is empty or invalid."));
	}

	FBorrowedArchiveHandle::FFailure Failure;
	auto Handle = MakeUnique<FBorrowedArchiveHandle>(Archive, Start, End, Failure);
	// FArchive's default Seek does nothing. Test a real displacement before reading any bytes.
	const bool bPrepared = Handle->Seek(1) && Handle->Seek(0) &&
	                       PrepareArchive(Policy, Budget, Load.Result, Load.Prepared, nullptr, MoveTemp(Handle));

	// Restore on parser and I/O failures too. Never clear an error owned by the caller's archive.
	Archive.Seek(Start);
	if (Archive.Tell() != Start || (Failure.Detail.IsEmpty() && HasArchiveError(Archive)))
	{
		if (!Failure.Detail.IsEmpty())
		{
			Failure.Detail += TEXT(" ");
		}
		Failure.Detail += TEXT("Could not restore the original package reader position.");
	}
	if (!Failure.Detail.IsEmpty())
	{
		return Fail(Load.Result, Failure.Error, MoveTemp(Failure.Detail));
	}
	return bPrepared;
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
	return LoadPackageImpl(FPaths::ConvertRelativePathToFull(Path), nullptr, Policy);
}

FLoadResult FModLoaderModule::LoadPackage(TConstArrayView<uint8> Data, const FLoadPolicy& Policy)
{
	FMemoryReaderView Reader(Data.GetData() && Data.Num() > 0 ? Data : TConstArrayView<uint8>{});
	return LoadPackageImpl({}, &Reader, Policy);
}

FLoadResult FModLoaderModule::LoadPackage(FArchive& Archive, const FLoadPolicy& Policy)
{
	return LoadPackageImpl({}, &Archive, Policy);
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

FLoadResult FModLoaderModule::LoadPackageImpl(FString Path, FArchive* Archive, const FLoadPolicy& Policy)
{
	FPackageLoad Load;
	Load.Result.Path = MoveTemp(Path);
	if (CanLoad(Policy, Load.Result))
	{
		TGuardValue<bool> Loading(bLoading, true);
		const Private::FPreparationBudget Budget{FPlatformTime::Seconds() + Policy.PreparationTimeoutSeconds};
		const bool bPrepared = Archive ? PrepareBorrowedArchive(*Archive, Policy, Budget, Load)
		                               : PrepareArchive(Policy, Budget, Load.Result, Load.Prepared);
		if (bPrepared && Budget.IsExpired())
		{
			Fail(Load.Result, ELoadError::TimedOut, TEXT("Mod package preparation timed out."));
		}
		else if (bPrepared)
		{
			CommitPackages(MakeArrayView(&Load, 1), Policy);
		}
	}
	PublishCompletion(ELoadOrigin::Manual, Load.Result.Path, MakeArrayView(&Load.Result, 1));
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
	// INVARIANT: A live GameInstance lease freezes the set of extension
	// packages. Revisit new packages once the last session ends.
	if (Package.Extensions.bDeclared && !SessionLease.IsUnique() && !Mounted.Contains(Package.ModId))
	{
		if (Result.Path.IsEmpty())
		{
			// Only the caller can supply the borrowed bytes again.
			return Fail(Result, ELoadError::Busy, TEXT("Retry loading this extension package after the session ends."));
		}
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
	// Check even implementations without automatic channels against the host SDK before mounting UE content.
	if (!Package.Implementations.IsEmpty() || !Package.Extensions.Contracts.IsEmpty() ||
	    !Package.Extensions.Provides.IsEmpty())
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
	const FString ReleaseId = Package.ModId + TEXT("-") + Package.Version;
	const auto* Release = Policy.GameplayReleases.Find(Package.ArchiveSha256);
	Package.GameplayRelease = Release ? *Release : FGameplayRelease{ReleaseId, ReleaseId};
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
			    if (!Entry.Value.SourcePath.IsEmpty())
			    {
				    Sources.Add(Entry.Key, Entry.Value.SourcePath);
			    }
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
		if (Record && !Record->SourcePath.IsEmpty() && FPaths::IsSamePath(Record->SourcePath, Entry.Value) &&
		    !Files.FileExists(*Entry.Value))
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
