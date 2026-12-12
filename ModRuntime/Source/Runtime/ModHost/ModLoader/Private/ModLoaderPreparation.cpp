// Copyright (c) 2026 Nelaric Contributors
/** @file ModLoaderPreparation.cpp
 * @brief Builds admitted portable content before mounting a batch.
 */
#include "ModLoaderModule.h"

#include "Async/Async.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/Timespan.h"
#include "ModPlatformProfile.h"
#include "ModPortableContent.h"
#include "ModPortablePreparation.h"
#include "Templates/Atomic.h"
#include "Templates/UnrealTemplate.h"

namespace Mod::Loader
{
namespace
{
using Private::Fail;
using Private::FPackageLoad;

// Preserve the diagnostic on the failing archive. None of the other successful
// reads may appear to callers as mounted when the transaction is abandoned.
FString RejectContentBatch(TArrayView<FPackageLoad> Loads, ELoadError Error, FString Detail)
{
	for (auto& Load : Loads)
	{
		if (Load.Result.IsSuccess())
		{
			Fail(Load.Result, Error, Detail);
		}
	}
	return Detail;
}

/// Immutable observation of a source selected for a deferred mount.
struct FSourceObservation
{
	int32 LoadIndex;
	FString Path;
	FString ArchiveSha256;
	FFileStatData Initial;

	bool IsCurrent() const
	{
		IPlatformFile& Files = IPlatformFile::GetPlatformPhysical();
		const auto Current = Files.GetStatData(*Path);
		return Initial.bIsValid && !Initial.bIsDirectory && Current.bIsValid && !Current.bIsDirectory &&
		       Files.IsSymlink(*Path) != ESymlinkResult::Symlink && Current.FileSize == Initial.FileSize &&
		       Current.CreationTime == Initial.CreationTime && Current.ModificationTime == Initial.ModificationTime;
	}
};

/// Worker input excludes borrowed readers, WASM and host callbacks.
struct FPortableBuild
{
	int32 LoadIndex;
	FPackageLoad Input;

	FPortableBuild(int32 Index, FPackageLoad& Load) : LoadIndex(Index)
	{
		Input.Prepared = MoveTemp(Load.Prepared);
		Input.Result.Path = Load.Result.Path;
		auto& Target = Input.Result.Package;
		const auto& Source = Load.Result.Package;
		Target.Guid = Source.Guid;
		Target.ModId = Source.ModId;
		Target.Version = Source.Version;
		Target.DisplayName = Source.DisplayName;
		Target.PackageRoot = Source.PackageRoot;
		Target.ArchiveSha256 = Source.ArchiveSha256;
	}
};

/** @brief Owns the portable inputs until the future is ready.
 * @details Only progress and cancellation are shared during generation.
 */
struct FContentWork
{
	ModContent::FModPlatformProfile Profile;
	TArray<FPortableBuild> Builds;
	TArray<FSourceObservation> Sources;
	// At most one decoded graph survives a hand-off to the game thread.
	TUniquePtr<ModContent::FPortableContent> Content;
	TMap<FString, FString> MaterialRequests;
	int32 RemainingTemplates = 64;
	int32 ChangedSource = INDEX_NONE;
	TAtomic<int32> Completed{0};
	TAtomic<bool> Cancelled{false};

	void Run(double Deadline)
	{
		const Private::FPreparationBudget Budget{Deadline, &Cancelled};
		// Build in admission order and stop at the first failing dependency.
		while (Completed.Load() < Builds.Num())
		{
			if (Budget.IsExpired())
			{
				return;
			}
			auto& [Result, Prepared] = Builds[Completed.Load()].Input;
			if (!Content)
			{
				Content = MakeUnique<ModContent::FPortableContent>();
				if (!Private::DecodePortableContent(Prepared, Result, Budget, *Content))
				{
					return;
				}
				FString Error;
				if (!ModContent::CollectMaterialRequests(*Content, RemainingTemplates, MaterialRequests, Error))
				{
					MaterialRequests.Reset();
					Fail(Result, ELoadError::InvalidArchive, MoveTemp(Error));
					return;
				}
				if (!MaterialRequests.IsEmpty())
				{
					// Yield the worker completely. A game-thread tick or the
					// synchronous caller resumes this same graph after loading.
					return;
				}
			}
			FString ShaderError;
			if (!ModContent::PrepareMaterialStreams(Profile, [&Budget]() { return Budget.IsExpired(); }, ShaderError))
			{
				Fail(Result, Budget.IsExpired() ? ELoadError::TimedOut : ELoadError::Incompatible,
				     Budget.IsExpired() ? FString(TEXT("Host material preparation timed out."))
				                        : MoveTemp(ShaderError));
				return;
			}
			const bool bReady = Private::PreparePortableContent(Prepared, *Content, Result, Budget, Profile);
			Content.Reset();
			Profile.MaterialMaps.Reset();
			// An empty native container list is legal for pure WASM only. Never
			// let a mixed Mod accidentally reach that shorter mount path.
			if (!bReady || !Result.IsSuccess() || Prepared.Containers.IsEmpty() || Prepared.StageRoot.IsEmpty() ||
			    Prepared.ContentRelativePath.IsEmpty())
			{
				if (Result.IsSuccess())
				{
					Fail(Result, ELoadError::CacheFailure,
					     TEXT("Portable content did not produce a complete artifact."));
				}
				return;
			}
			Prepared.bPortable = true;
			Prepared.PortableContent.Reset();
			++Completed;
		}
		// A replacement can preserve file size and timestamps. Check the
		// actual bytes on the worker, then check the stamp again on commit.
		for (const auto& Source : Sources)
		{
			if (!Source.IsCurrent() || !Private::VerifyDeferredSource(Source.Path, Source.ArchiveSha256, Budget))
			{
				ChangedSource = Source.LoadIndex;
				return;
			}
		}
	}
};
} // namespace

uint64 Private::FPreparationBudget::PortableByteLimit()
{
	// Limit the whole batch to one maximum-sized L0/L1 pair and leave
	// headroom for decoding, native output and the running game.
	constexpr uint64 MaxBatchBytes = uint64(ModContent::MaxSectionSize) * 2;
	return FMath::Min(MaxBatchBytes, FPlatformMemory::GetStats().AvailablePhysical / 4);
}

/** @brief Keeps the game-thread outcomes and dependency order intact.
 * @details Mixed batches wait for every build before the first mount.
 */
struct FModLoaderModule::FContentBatch
{
	ELoadOrigin Origin;
	FString Directory;
	double Deadline;
	TArray<FPackageLoad> Loads;
	TArray<int32> Order;
	TSharedRef<FContentWork, ESPMode::ThreadSafe> Work = MakeShared<FContentWork, ESPMode::ThreadSafe>();
	TFuture<void> Worker;
	TArray<FSoftObjectPath> MaterialPaths;
	TSharedPtr<FStreamableHandle> MaterialLoad;

	void Start()
	{
		IPlatformFile& Files = IPlatformFile::GetPlatformPhysical();
		for (const int32 Index : Order)
		{
			auto& Load = Loads[Index];
			if (!Load.Result.Path.IsEmpty())
			{
				Work->Sources.Add(
				    {Index, Load.Result.Path, Load.Result.Package.ArchiveSha256, Files.GetStatData(*Load.Result.Path)});
			}
			if (Load.Prepared.PortableContent)
			{
				Work->Builds.Emplace(Index, Load);
			}
		}
		// Release snapshots rejected by selection or superseded by a duplicate.
		// The selected inputs have already moved into the worker's build list.
		for (auto& Load : Loads)
		{
			Load.Prepared.PortableContent.Reset();
		}
		// Never access the module, host callbacks or borrowed archive on a
		// worker. A cancelled worker can finish after its PIE session ends.
		Work->Profile = ModContent::CapturePlatformProfile();
		Dispatch();
	}

	void Dispatch()
	{
		Worker = Async(EAsyncExecution::ThreadPool, [Job = Work, End = Deadline] { Job->Run(End); });
	}

	// Only access shared graph state after the previous future completed.
	// True means the worker or a host stream is still in flight.
	bool AdvanceMaterials()
	{
		if (!Worker.IsReady() || HasExpired() || Work->Cancelled.Load() || Work->MaterialRequests.IsEmpty())
		{
			return false;
		}
		auto& Result = Work->Builds[Work->Completed.Load()].Input.Result;
		FString Error;
		if (!MaterialLoad)
		{
			if (!ModContent::ResolveMaterialPaths(Work->MaterialRequests, MaterialPaths, Error))
			{
				return Fail(Result, ELoadError::Incompatible, MoveTemp(Error));
			}
			if (MaterialPaths.ContainsByPredicate([](const FSoftObjectPath& Path) { return !Path.ResolveObject(); }))
			{
				if (!UAssetManager::IsInitialized())
				{
					return Fail(Result, ELoadError::BackendUnavailable,
					            TEXT("Host material streaming is unavailable."));
				}
				MaterialLoad = UAssetManager::GetStreamableManager().RequestAsyncLoad(MaterialPaths);
				if (!MaterialLoad)
				{
					return Fail(Result, ELoadError::InputUnavailable,
					            TEXT("Could not request the host shader templates."));
				}
			}
		}
		if (MaterialLoad)
		{
			// Manual loading pumps UE's async loader with the original
			// deadline. Startup, watcher and profile loads only poll.
			if (Origin == ELoadOrigin::Manual && !MaterialLoad->HasLoadCompleted() && !MaterialLoad->WasCanceled())
			{
				const float Remaining = static_cast<float>(Deadline - FPlatformTime::Seconds());
				if (Remaining > 0.0f)
				{
					MaterialLoad->WaitUntilComplete(Remaining);
				}
			}
			if (MaterialLoad->WasCanceled())
			{
				return Fail(Result, ELoadError::InputUnavailable, TEXT("Host material streaming was cancelled."));
			}
			if (!MaterialLoad->HasLoadCompleted())
			{
				if (Origin != ELoadOrigin::Manual)
				{
					return true;
				}
				MaterialLoad->CancelHandle();
				return Fail(Result, ELoadError::TimedOut, TEXT("Timed out while loading host materials."));
			}
		}
		if (HasExpired() || Work->Cancelled.Load())
		{
			return false;
		}
		if (!ModContent::CaptureMaterialMaps(Work->Profile, Work->MaterialRequests, MaterialPaths, Error))
		{
			return Fail(Result, ELoadError::Incompatible, MoveTemp(Error));
		}
		// The catalog retains shader resources independently of UObjects.
		MaterialLoad.Reset();
		MaterialPaths.Reset();
		Work->MaterialRequests.Reset();
		Dispatch();
		return true;
	}

	void Cancel(TArray<TFuture<void>>& Retired)
	{
		Work->Cancelled.Store(true);
		if (MaterialLoad && !MaterialLoad->HasLoadCompleted() && !MaterialLoad->WasCanceled())
		{
			MaterialLoad->CancelHandle();
		}
		if (Worker.IsValid() && !Worker.IsReady())
		{
			Retired.Add(MoveTemp(Worker));
		}
	}

	bool HasExpired() const
	{
		return FPlatformTime::Seconds() >= Deadline;
	}

	FString Collect()
	{
		for (auto& Build : Work->Builds)
		{
			auto& Load = Loads[Build.LoadIndex];
			if (!Build.Input.Result.IsSuccess())
			{
				Fail(Load.Result, Build.Input.Result.Error, MoveTemp(Build.Input.Result.Detail));
				return Load.Result.Package.ModId + TEXT(": ") + Load.Result.Detail;
			}
			Load.Prepared = MoveTemp(Build.Input.Prepared);
		}
		if (Work->Completed.Load() != Work->Builds.Num())
		{
			return TEXT("The portable content batch did not finish.");
		}
		// A file can disappear during asynchronous generation. Its authenticated
		// snapshot is still owned, but it must no longer start a new session.
		for (const auto& Source : Work->Sources)
		{
			auto& Result = Loads[Source.LoadIndex].Result;
			if (Work->ChangedSource == Source.LoadIndex || !Source.IsCurrent())
			{
				Fail(Result, ELoadError::InputUnavailable, TEXT("The Mod archive changed during asset preparation."));
				return Result.Package.ModId + TEXT(": ") + Result.Detail;
			}
		}
		return {};
	}
};

FContentPreparationProgress FModLoaderModule::GetContentPreparationProgress() const
{
	check(IsInGameThread());
	if (PendingContent)
	{
		const auto& Work = *PendingContent->Work;
		return {PendingContent->Origin, Work.Completed.Load(), Work.Builds.Num()};
	}
	return {};
}

FString FModLoaderModule::PrepareAndMount(TArray<FPackageLoad>& Loads, TArray<int32>&& Order, ELoadOrigin Origin,
                                          const FString& Directory, double Deadline)
{
	if (!Order.ContainsByPredicate([&Loads](int32 Index) { return Loads[Index].Prepared.PortableContent.IsValid(); }))
	{
		return MountInDependencyOrder(Order, Loads, {Deadline});
	}
	if (!CanMountInCurrentSession() || bNeedsRestart || !FPlatformProcess::SupportsMultithreading() || !GThreadPool)
	{
		return RejectContentBatch(Loads, ELoadError::BackendUnavailable,
		                          TEXT("The current session cannot prepare portable Mod content."));
	}
	if (FPlatformTime::Seconds() >= Deadline)
	{
		return RejectContentBatch(Loads, ELoadError::TimedOut, TEXT("Mod package preparation timed out."));
	}

	auto Batch = MakeShared<FContentBatch, ESPMode::ThreadSafe>();
	Batch->Origin = Origin;
	Batch->Directory = Directory;
	Batch->Deadline = Deadline;
	Batch->Order = MoveTemp(Order);
	Batch->Loads = MoveTemp(Loads);
	Batch->Start();
	if (Origin != ELoadOrigin::Manual)
	{
		PendingContent = Batch;
		return {};
	}

	// Each worker finishes before the game thread handles material imports.
	// No worker can block this synchronous call by waiting on a callback.
	do
	{
		const double Remaining = Deadline - FPlatformTime::Seconds();
		if (Remaining > 0.0)
		{
			Batch->Worker.WaitFor(FTimespan::FromSeconds(Remaining));
		}
	} while (!bNeedsRestart && CanMountInCurrentSession() && Batch->AdvanceMaterials());
	FString Error = FinishPreparation(*Batch);
	Loads = MoveTemp(Batch->Loads);
	return Error;
}

FString FModLoaderModule::FinishPreparation(FContentBatch& Batch)
{
	if (bNeedsRestart || !CanMountInCurrentSession())
	{
		Batch.Cancel(RetiredWorkers);
		return RejectContentBatch(Batch.Loads,
		                          bNeedsRestart ? ELoadError::RestartRequired : ELoadError::BackendUnavailable,
		                          TEXT("The Mod session ended during asset preparation."));
	}
	if (!Batch.Worker.IsReady() || Batch.HasExpired())
	{
		Batch.Cancel(RetiredWorkers);
		return RejectContentBatch(Batch.Loads, ELoadError::TimedOut, TEXT("Portable Mod asset preparation timed out."));
	}
	FString Error = Batch.Collect();
	if (!Error.IsEmpty())
	{
		return RejectContentBatch(Batch.Loads, ELoadError::PlanRejected, MoveTemp(Error));
	}
	// A caller may have acquired a session lease after host admission.
	if (!SessionLease.IsUnique() &&
	    Batch.Order.ContainsByPredicate([&Batch](int32 Index)
	                                    { return Batch.Loads[Index].Result.Package.Extensions.bDeclared; }))
	{
		bRescanWhenSessionEnds = true;
		return RejectContentBatch(Batch.Loads, ELoadError::Busy, TEXT("The Mod selection is in use by a session."));
	}
	const Private::FPreparationBudget Budget{Batch.Deadline, &Batch.Work->Cancelled};
	for (const int32 Index : Batch.Order)
	{
		auto& Load = Batch.Loads[Index];
		if (Load.Prepared.bPortable && !Private::ValidatePortableImports(Load.Prepared, Load.Result, Budget))
		{
			return RejectContentBatch(Batch.Loads, ELoadError::PlanRejected,
			                          Load.Result.Package.ModId + TEXT(": ") + Load.Result.Detail);
		}
	}
	// Source observations may involve physical I/O. Recheck immediately before
	// the first mount and retain the existing all-or-rollback mount behavior.
	if (Batch.HasExpired())
	{
		return RejectContentBatch(Batch.Loads, ELoadError::TimedOut, TEXT("Portable Mod asset preparation timed out."));
	}
	return MountInDependencyOrder(Batch.Order, Batch.Loads, Budget);
}

void FModLoaderModule::TickContentPreparation()
{
	RetiredWorkers.RemoveAllSwap([](const TFuture<void>& Worker) { return Worker.IsReady(); });
	if (!PendingContent || (!PendingContent->Worker.IsReady() && !PendingContent->HasExpired() && !bNeedsRestart))
	{
		return;
	}
	// A callback during the native mount can end PIE. Hold this batch until
	// the call unwinds, but never deliver it to a subsequent session.
	auto Batch = PendingContent;
	FString PlanError;
	{
		TGuardValue<bool> Loading(bLoading, true);
		if (!bNeedsRestart && CanMountInCurrentSession() && Batch->AdvanceMaterials())
		{
			return;
		}
		PlanError = FinishPreparation(*Batch);
	}
	if (PendingContent != Batch)
	{
		return;
	}
	PendingContent.Reset();
	if (!CanMountInCurrentSession())
	{
		return;
	}
	if (Batch->Origin == ELoadOrigin::Startup)
	{
		CompleteStartup(Batch->Directory, TakeLoadResults(Batch->Loads, Batch->Directory, MoveTemp(PlanError)));
	}
	else
	{
		const auto Results = TakeLoadResults(Batch->Loads, Batch->Directory,
		                                     Batch->Origin == ELoadOrigin::Profile ? MoveTemp(PlanError) : FString());
		LogLoadResults(Results);
		PublishCompletion(Batch->Origin, Batch->Directory, Results);
	}
}

void FModLoaderModule::CancelContentPreparation()
{
	if (PendingContent)
	{
		PendingContent->Cancel(RetiredWorkers);
		PendingContent.Reset();
	}
}

void FModLoaderModule::ShutdownPreparation()
{
	CancelContentPreparation();
	DirectoryWatch.Shutdown();
	for (auto& Worker : RetiredWorkers)
	{
		Worker.Wait();
	}
	RetiredWorkers.Reset();
}
} // namespace Mod::Loader
