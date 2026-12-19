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

/// Exposes the borrowed range [Start, End) for synchronous verification.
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

bool PrepareBorrowedArchive(FArchive& Archive, Private::FPreparationBudget Budget, FPackageLoad& Load,
                            const TSet<FString>& MountedIds)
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
	                       PrepareArchive(Budget, Load.Result, Load.Prepared, &MountedIds, MoveTemp(Handle));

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

FString FindAdmissionFailure(TConstArrayView<FPackageLoad> Loads, const FPackageSelection& Selection)
{
	for (const auto& Load : Loads)
	{
		const auto& Result = Load.Result;
		const bool bExcluded = !Result.Package.ModId.IsEmpty() && !Result.Package.MatchesSelection(Selection);
		if (!Result.IsSuccess() && Result.Error != ELoadError::NotSelected && Result.Error != ELoadError::Busy &&
		    !bExcluded &&
		    (Result.Package.Extensions.bDeclared || !Result.Package.Implementations.IsEmpty() ||
		     !Result.Package.ProgramFiles.IsEmpty()))
		{
			return TEXT("Extension archive rejected: ") + FPaths::GetCleanFilename(Result.Path) + TEXT(": ") +
			       Result.Detail;
		}
	}
	return {};
}
} // namespace

TArray<FLoadResult> FModLoaderModule::TakeLoadResults(TArrayView<FPackageLoad> Loads, const FString& Directory,
                                                      FString PlanError)
{
	TArray<FLoadResult> Results;
	Results.Reserve(Loads.Num() + int32(!PlanError.IsEmpty()));
	for (auto& Load : Loads)
	{
		Results.Add(MoveTemp(Load.Result));
	}
	if (!PlanError.IsEmpty())
	{
		FLoadResult& Plan = Results.AddDefaulted_GetRef();
		Plan.Path = Directory;
		Fail(Plan, ELoadError::PlanRejected, MoveTemp(PlanError));
	}
	return Results;
}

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
	TArray<FLoadResult> Results = LoadBatch(Source, Policy, &Paths, ELoadOrigin::Manual);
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
	if (bLoading || bBroadcasting || PendingContent)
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
	TArray<FLoadResult> Results = LoadBatch(Path, Policy, nullptr, ELoadOrigin::Manual);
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
	TArray<FPackageLoad> Loads;
	auto& Load = Loads.AddDefaulted_GetRef();
	Load.Result.Path = MoveTemp(Path);
	if (CanLoad(Policy, Load.Result))
	{
		TGuardValue<bool> Loading(bLoading, true);
		uint64 RemainingBytes = Private::FPreparationBudget::PortableByteLimit();
		const Private::FPreparationBudget Budget{FPlatformTime::Seconds() + Policy.PreparationTimeoutSeconds, nullptr,
		                                         &RemainingBytes};
		TSet<FString> KnownIds;
		for (const auto& Entry : Mounted)
		{
			KnownIds.Add(Entry.Key);
		}
		const bool bPrepared = Archive ? PrepareBorrowedArchive(*Archive, Budget, Load, KnownIds)
		                               : PrepareArchive(Budget, Load.Result, Load.Prepared, &KnownIds);
		if (bPrepared && Budget.IsExpired())
		{
			Fail(Load.Result, ELoadError::TimedOut, TEXT("Mod package preparation timed out."));
		}
		else if (bPrepared)
		{
			CommitPackages(Loads, Policy, ELoadOrigin::Manual, {}, Budget.Deadline);
		}
	}
	auto& Result = Loads[0].Result;
	PublishCompletion(ELoadOrigin::Manual, Result.Path, MakeArrayView(&Result, 1));
	return MoveTemp(Result);
}

TArray<FLoadResult> FModLoaderModule::LoadBatch(const FString& Directory, const FLoadPolicy& Policy,
                                                const TArray<FString>* ExplicitPaths, ELoadOrigin Origin)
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
	uint64 RemainingBytes = Private::FPreparationBudget::PortableByteLimit();
	const Private::FPreparationBudget Budget{Deadline, nullptr, &RemainingBytes};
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
		if (!Private::FindArchives(Budget, Paths, ScanResult))
		{
			return {MoveTemp(ScanResult)};
		}
		if (Origin == ELoadOrigin::Startup)
		{
			DirectoryWatch.RecordStartupPaths(Paths);
		}
	}

	// Check pins before reserving a Mod ID. Only the first eligible
	// archive needs a snapshot, even across builds of one revision.
	TSet<FString> KnownIds;
	for (const auto& Entry : Mounted)
	{
		KnownIds.Add(Entry.Key);
	}
	TArray<FPackageLoad> Loads;
	Loads.Reserve(Paths.Num());
	for (FString& Path : Paths)
	{
		auto& Load = Loads.AddDefaulted_GetRef();
		Load.Result.Path = MoveTemp(Path);
		const uint64 BeforePreparation = RemainingBytes;
		if (Budget.IsExpired())
		{
			Fail(Load.Result, ELoadError::TimedOut, TEXT("Mod package preparation timed out."));
		}
		else if (PrepareArchive(Budget, Load.Result, Load.Prepared, &KnownIds) &&
		         Load.Result.Package.MatchesSelection(Policy.Selection))
		{
			KnownIds.Add(Load.Result.Package.ModId);
		}
		else
		{
			RemainingBytes = BeforePreparation;
			Load.Prepared.PortableContent.Reset();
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
		return TakeLoadResults(Loads, Directory, {});
	}

	FString PlanError = CommitPackages(Loads, Policy, Origin, Directory, Deadline);
	return TakeLoadResults(Loads, Directory, MoveTemp(PlanError));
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
	if (!Package.Implementations.IsEmpty() || !Package.ProgramFiles.IsEmpty() ||
	    !Package.Extensions.Contracts.IsEmpty() || !Package.Extensions.Provides.IsEmpty() ||
	    !Package.Extensions.Services.IsEmpty())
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

FString FModLoaderModule::CommitPackages(TArray<FPackageLoad>& Loads, const FLoadPolicy& Policy, ELoadOrigin Origin,
                                         const FString& Directory, double Deadline)
{
	// A candidate from an existing mount has no archive to commit.
	struct FCandidate
	{
		const FMountedPackage* Package;
		int32 LoadIndex = INDEX_NONE;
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
	for (int32 Index = 0; Index < Loads.Num(); ++Index)
	{
		auto& Result = Loads[Index].Result;
		if (Result.IsSuccess() && AdmitPackage(Policy, Result))
		{
			Candidates.Add({&Result.Package, Index});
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
		if (bPlanAccepted)
		{
			// A pin may have excluded the resident archive, or the first
			// prepared candidate may have failed admission. A verification-only
			// duplicate must never become a mountable package in its place.
			for (const int32 Selected : Order)
			{
				const auto& Candidate = Candidates[Selected];
				if (Candidate.LoadIndex == INDEX_NONE)
				{
					continue;
				}
				const FString& Id = Candidate.Package->ModId;
				const auto* Existing = Mounted.Find(Id);
				if (Existing || Loads[Candidate.LoadIndex].Prepared.bSkipped)
				{
					ELoadError Reason = ELoadError::Conflict;
					PlanError = Id + TEXT(": the selected archive conflicts with an existing revision.");
					if (Existing && !Existing->IsAvailableForSessions())
					{
						Reason = ELoadError::Busy;
						PlanError = Id + TEXT(": this mod is awaiting unload.");
					}
					Fail(Loads[Candidate.LoadIndex].Result, Reason, PlanError);
					bPlanAccepted = false;
					break;
				}
			}
		}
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

	// Only indices survive the transfer of a deferred batch to the ticker.
	TArray<int32> MountOrder;
	MountOrder.Reserve(Order.Num());
	for (const int32 Index : Order)
	{
		const int32 LoadIndex = Candidates[Index].LoadIndex;
		if (LoadIndex != INDEX_NONE)
		{
			MountOrder.Add(LoadIndex);
		}
	}
	return PrepareAndMount(Loads, MoveTemp(MountOrder), Origin, Directory, Deadline);
}

FString FModLoaderModule::MountInDependencyOrder(TConstArrayView<int32> MountOrder, TArrayView<FPackageLoad> Loads,
                                                 Private::FPreparationBudget Budget)
{
	// Validate every candidate before registering the first mount point.
	TArray<TSharedPtr<Private::FMountPlan>> Plans;
	FString PlanError = Private::PrepareMountPlans(MountOrder, Loads, Budget, Plans);
	TSet<const FPackageLoad*> Committed;
	TArray<FPackageLoad*> NewMounts;
	for (const int32 Index : MountOrder)
	{
		auto* Load = &Loads[Index];
		FLoadResult& Result = Load->Result;
		if (!PlanError.IsEmpty())
		{
			if (Result.IsSuccess())
			{
				Fail(Result, ELoadError::PlanRejected, PlanError);
			}
			continue;
		}
		if (Budget.IsExpired())
		{
			Fail(Result, ELoadError::TimedOut, TEXT("The Mod batch expired before mounting."));
		}
		else
		{
			Commit(Load->Prepared, *Plans[Index], Result, Budget);
		}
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
	if (PlanError.IsEmpty() && !NewMounts.IsEmpty())
	{
		// Map growth can relocate records during Commit. Take references only
		// once the complete set is staged and before exposing any new lease.
		TArray<Private::FMountedResources*> Registrations;
		for (const auto* Load : NewMounts)
		{
			Registrations.Add(&Mounted.FindChecked(Load->Result.Package.ModId).Resources);
		}
		if (!CanMountInCurrentSession() || bNeedsRestart || Budget.IsExpired())
		{
			PlanError = TEXT("Mod content preparation expired or the session ended before publication.");
		}
		else if (!SessionLease.IsUnique() &&
		         NewMounts.ContainsByPredicate([](const FPackageLoad* Load)
		                                       { return Load->Result.Package.Extensions.bDeclared; }))
		{
			bRescanWhenSessionEnds = true;
			PlanError = TEXT("The Mod selection is in use by a session.");
		}
		else if (!Private::PublishRegistries(Registrations, PlanError) && PlanError.IsEmpty())
		{
			PlanError = TEXT("The Mod asset registries could not be published.");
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
			const FString& Id = Load->Result.Package.ModId;
			Mounted.FindChecked(Id).bPendingCommit = false;
			WatchExclusions.Remove(Id);
		}
	}

	// The plan applied all pins before grouping by revision. Return the
	// resident archive and its actual digest for every redundant copy.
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
			    // Borrowed mounts have no path, but still reserve their ID.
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
			const auto* Existing = Mounted.Find(Result.Package.ModId);
			// A digest pin can distinguish two builds of the same revision.
			if (WatchExclusions.Contains(Result.Package.ModId) ||
			    (Result.IsSuccess() && Existing && Existing->IsAvailableForSessions() &&
			     Existing->Package.IsSameRevision(Result.Package) &&
			     Existing->Package.MatchesSelection(WatchPolicy.Selection) &&
			     Result.Package.MatchesSelection(WatchPolicy.Selection)))
			{
				continue;
			}
			if (Load.Prepared.bSkipped && !Existing && Result.Package.MatchesSelection(WatchPolicy.Selection) &&
			    !Loads.ContainsByPredicate(
			        [this, &Result](const FPackageLoad& Previous)
			        {
				        return Previous.Result.IsSuccess() && !Previous.Prepared.bSkipped &&
				               Previous.Result.Package.ModId == Result.Package.ModId &&
				               Previous.Result.Package.MatchesSelection(WatchPolicy.Selection);
			        }))
			{
				// The source that owned the snapshot was removed or changed
				// during the scan. Rescan before choosing another path.
				DirectoryWatch.RequestRescan();
				continue;
			}
			Loads.Add(MoveTemp(Load));
		}
		if (!Loads.IsEmpty())
		{
			const FString Directory = DirectoryWatch.GetDirectory();
			CommitPackages(Loads, WatchPolicy, ELoadOrigin::DirectoryWatch, Directory, Changes.Deadline);
			Results = TakeLoadResults(Loads, Directory, {});
		}
	}
	if (!Results.IsEmpty() && CanMountInCurrentSession())
	{
		LogLoadResults(Results);
		const FString Directory = DirectoryWatch.GetDirectory();
		PublishCompletion(ELoadOrigin::DirectoryWatch, Directory, Results);
	}
}

void FModLoaderModule::NotifyBeforeUnload(FMountedRecord& Record)
{
	if (!Record.bPendingCommit && !Record.bUnloadNotified)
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
	return !bSessionEnding && !IsEngineExitRequested() && !IsRunningCommandlet() &&
	       (Private::IsGameProcess() || IsPIEActive());
}

bool FModLoaderModule::CanLoad(const FLoadPolicy& Policy, FLoadResult& Result) const
{
	if (!IsInGameThread())
	{
		return Fail(Result, ELoadError::WrongThread, TEXT("Call the mod loader on the game thread."));
	}
	if (bLoading || PendingContent)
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

void FModLoaderModule::Commit(const FPreparedPackage& Prepared, const Private::FMountPlan& Plan, FLoadResult& Result,
                              Private::FPreparationBudget Budget)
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
	if (Result.Package.Extensions.bDeclared && !SessionLease.IsUnique())
	{
		bRescanWhenSessionEnds = true;
		Fail(Result, ELoadError::Busy, TEXT("The Mod selection is in use by a session."));
		return;
	}
	if (Private::MountPrepared(Prepared, Plan, Result, Record.Resources, Budget))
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
