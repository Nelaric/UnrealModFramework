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

	/** @brief Rechecks a physical source without following symlinks.
	 * @return True when the file identity and observed stamps agree.
	 */
	bool IsCurrent() const
	{
		IPlatformFile& Files = IPlatformFile::GetPlatformPhysical();
		const auto Current = Files.GetStatData(*Path);
		return Initial.bIsValid && !Initial.bIsDirectory && Current.bIsValid && !Current.bIsDirectory &&
		       Files.IsSymlink(*Path) != ESymlinkResult::Symlink && Current.FileSize == Initial.FileSize &&
		       Current.CreationTime == Initial.CreationTime && Current.ModificationTime == Initial.ModificationTime;
	}
};

/// Worker input excludes borrowed readers, programs and callbacks.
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
	ModContent::FShaderRequests ShaderRequests;
	int32 RemainingTemplates = 64;
	int32 ChangedSource = INDEX_NONE;
	TAtomic<int32> Completed{0};
	TAtomic<bool> Cancelled{false};

	/** @brief Builds selected packages in dependency order.
	 * @param Deadline Time limit shared by all worker runs.
	 */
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
				if (!ModContent::CollectShaderRequests(*Content, Profile, RemainingTemplates, ShaderRequests, Error))
				{
					ShaderRequests = {};
					Fail(Result, ELoadError::InvalidArchive, MoveTemp(Error));
					return;
				}
				if (!ShaderRequests.IsEmpty())
				{
					// Yield the worker completely. A game-thread tick or the
					// synchronous caller resumes this same graph after loading.
					return;
				}
			}
			FString ShaderError;
			if (!ModContent::PrepareShaderStreams(Profile, [&Budget]() { return Budget.IsExpired(); }, ShaderError))
			{
				Fail(Result, Budget.IsExpired() ? ELoadError::TimedOut : ELoadError::Incompatible,
				     Budget.IsExpired() ? FString(TEXT("Host shader preparation timed out.")) : MoveTemp(ShaderError));
				return;
			}
			const bool bReady = Private::PreparePortableContent(Prepared, *Content, Result, Budget, Profile);
			Content.Reset();
			Profile.MaterialMaps.Reset();
			Profile.NiagaraMaps.Reset();
			// A mixed Mod must never take the program-only mount path.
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
	TArray<FSoftObjectPath> ShaderPaths;
	TSharedPtr<FStreamableHandle> ShaderLoad;
	/// Set on the game thread while collecting worker results.
	bool bSourceChanged = false;

	/// Transfers selected snapshots and starts the first worker.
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

	/// Advances the graph until it needs the game thread again.
	void Dispatch()
	{
		Worker = Async(EAsyncExecution::ThreadPool, [Job = Work, End = Deadline] { Job->Run(End); });
	}

	/** @brief Captures shader resources between worker runs.
	 * @return True while a worker or a host stream remains in flight.
	 */
	bool AdvanceShaders()
	{
		if (!Worker.IsReady() || HasExpired() || Work->Cancelled.Load() || Work->ShaderRequests.IsEmpty())
		{
			return false;
		}
		auto& Result = Work->Builds[Work->Completed.Load()].Input.Result;
		FString Error;
		if (!ShaderLoad)
		{
			if (!ModContent::ResolveShaderPaths(Work->ShaderRequests, ShaderPaths, Error))
			{
				return Fail(Result, ELoadError::Incompatible, MoveTemp(Error));
			}
			if (ShaderPaths.ContainsByPredicate([](const FSoftObjectPath& Path) { return !Path.ResolveObject(); }))
			{
				if (!UAssetManager::IsInitialized())
				{
					return Fail(Result, ELoadError::BackendUnavailable, TEXT("Host shader streaming is unavailable."));
				}
				ShaderLoad = UAssetManager::GetStreamableManager().RequestAsyncLoad(ShaderPaths);
				if (!ShaderLoad)
				{
					return Fail(Result, ELoadError::InputUnavailable,
					            TEXT("Could not request the host shader templates."));
				}
			}
		}
		if (ShaderLoad)
		{
			// Manual loading pumps UE's async loader with the original
			// deadline. Startup and watched loads only poll.
			if (Origin == ELoadOrigin::Manual && !ShaderLoad->HasLoadCompleted() && !ShaderLoad->WasCanceled())
			{
				const float Remaining = static_cast<float>(Deadline - FPlatformTime::Seconds());
				if (Remaining > 0.0f)
				{
					ShaderLoad->WaitUntilComplete(Remaining);
				}
			}
			if (ShaderLoad->WasCanceled())
			{
				return Fail(Result, ELoadError::InputUnavailable, TEXT("Host shader streaming was cancelled."));
			}
			if (!ShaderLoad->HasLoadCompleted())
			{
				if (Origin != ELoadOrigin::Manual)
				{
					return true;
				}
				ShaderLoad->CancelHandle();
				return Fail(Result, ELoadError::TimedOut, TEXT("Timed out while loading host shaders."));
			}
		}
		if (HasExpired() || Work->Cancelled.Load())
		{
			return false;
		}
		if (!ModContent::CaptureShaderMaps(Work->Profile, Work->ShaderRequests, ShaderPaths, Error))
		{
			return Fail(Result, ELoadError::Incompatible, MoveTemp(Error));
		}
		// The catalog retains shader resources independently of UObjects.
		ShaderLoad.Reset();
		ShaderPaths.Reset();
		Work->ShaderRequests = {};
		Dispatch();
		return true;
	}

	/** @brief Cancels a pending stream and signals the worker to stop.
	 * @param Retired Receives workers that still own their inputs.
	 */
	void Cancel(TArray<TFuture<void>>& Retired)
	{
		Work->Cancelled.Store(true);
		if (ShaderLoad && !ShaderLoad->HasLoadCompleted() && !ShaderLoad->WasCanceled())
		{
			ShaderLoad->CancelHandle();
		}
		if (Worker.IsValid() && !Worker.IsReady())
		{
			Retired.Add(MoveTemp(Worker));
		}
	}

	/** @brief Checks the shared preparation deadline.
	 * @return True once the original time budget has elapsed.
	 */
	bool HasExpired() const
	{
		return FPlatformTime::Seconds() >= Deadline;
	}

	/** @brief Merges the worker outputs and checks input file stamps.
	 * @return An empty string on success, otherwise the batch error.
	 */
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
				bSourceChanged = true;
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

	// Each worker finishes before the game thread handles shader imports.
	// No worker can block this synchronous call by waiting on a callback.
	do
	{
		const double Remaining = Deadline - FPlatformTime::Seconds();
		if (Remaining > 0.0)
		{
			Batch->Worker.WaitFor(FTimespan::FromSeconds(Remaining));
		}
	} while (!bNeedsRestart && CanMountInCurrentSession() && Batch->AdvanceShaders());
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
	// A game instance can acquire a lease during an automatic build.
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
	// The native lookups share the original wall-clock deadline.
	if (Batch.HasExpired())
	{
		return RejectContentBatch(Batch.Loads, ELoadError::TimedOut, TEXT("Portable Mod asset preparation timed out."));
	}
	return MountInDependencyOrder(Batch.Order, Batch.Loads, Budget);
}

void FModLoaderModule::TickContentPreparation()
{
	RetiredWorkers.RemoveAllSwap([](const TFuture<void>& Worker) { return Worker.IsReady(); });
	if (!PendingContent || (!PendingContent->Worker.IsReady() && !PendingContent->HasExpired() && !bNeedsRestart &&
	                        CanMountInCurrentSession()))
	{
		return;
	}
	// A callback during the native mount can end PIE. Hold this batch until
	// the call unwinds, but never deliver it to a subsequent session.
	auto Batch = PendingContent;
	FString PlanError;
	{
		TGuardValue<bool> Loading(bLoading, true);
		if (!bNeedsRestart && CanMountInCurrentSession() && Batch->AdvanceShaders())
		{
			return;
		}
		if (PendingContent != Batch)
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
	// Replay a changed physical input even when the watcher missed an
	// in-place replacement that preserved the file size and timestamps.
	if (Batch->bSourceChanged && !DirectoryWatch.GetDirectory().IsEmpty())
	{
		DirectoryWatch.RequestRescan();
	}
	if (Batch->Origin == ELoadOrigin::Startup)
	{
		CompleteStartup(Batch->Directory, TakeLoadResults(Batch->Loads, Batch->Directory, MoveTemp(PlanError)));
	}
	else
	{
		const auto Results = TakeLoadResults(Batch->Loads, Batch->Directory, {});
		LogLoadResults(Results);
		PublishCompletion(Batch->Origin, Batch->Directory, Results);
	}
}

void FModLoaderModule::CancelContentPreparation()
{
	if (PendingContent)
	{
		auto Batch = MoveTemp(PendingContent);
		Batch->Cancel(RetiredWorkers);
	}
}

void FModLoaderModule::ShutdownPreparation()
{
	bSessionEnding = true;
	CancelContentPreparation();
	DirectoryWatch.Shutdown();
	for (auto& Worker : RetiredWorkers)
	{
		Worker.Wait();
	}
	RetiredWorkers.Reset();
}
} // namespace Mod::Loader
