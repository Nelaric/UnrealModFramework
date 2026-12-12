// Copyright (c) 2026 Nelaric Contributors
/** @file ModAcquisitionSubsystem.cpp
 * @brief Aggregates provider catalogs and controls game-instance transfer
 * lifetimes.
 */
#include "ModAcquisitionSubsystem.h"
#include "ModTransferQueue.h"
#include "Async/Async.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "HAL/FileManager.h"
#include "ModDistributionSettings.h"
#include "ModProfiles.h"

namespace Mod::Management
{
namespace
{
struct FSearchBatch
{
	TArray<FModProviderResult> Results;
	int32 Outstanding = 0;
};

void RemoveStagingFile(const FString& Path)
{
	if (!Path.IsEmpty())
	{
		IFileManager::Get().Delete(*Path, false, false, true);
	}
}
} // namespace

FTransfer::~FTransfer()
{
	RemoveStagingFile(Destination);
	for (const FReadyArchive& Entry : Ready)
	{
		RemoveStagingFile(Entry.StagingFile);
	}
}

FTransferQueue::FTransferQueue(UModAcquisitionSubsystem& InOwner) : Owner(&InOwner)
{
}

FGuid FTransferQueue::Search(ULocalPlayer* Player, FModProviderRequest Request)
{
	const FGuid Id = FGuid::NewGuid();
	Request.Operation = EModProviderOperation::Search;
	Request.FilePath.Reset();
	TArray<FName> Sources = Distribution::GetEnabledProviders();
	if (!Request.Listing.Provider.IsNone())
	{
		Sources = {Request.Listing.Provider};
	}
	else if (!Distribution::GetSettings().bEnableCrossProviderSearch)
	{
		Sources = {Distribution::GetSettings().DefaultProvider};
	}
	Sources.RemoveAll([](FName Name) { return !Distribution::Supports(Name, EModProviderOperation::Search); });
	Searches.Add(Id);
	auto Batch = MakeShared<FSearchBatch>();
	Batch->Outstanding = Sources.Num();
	Batch->Results.SetNum(Sources.Num());
	// Defer even an empty or synchronous search so callers can associate the returned ID first.
	const auto Complete = [Weak = TWeakPtr<FTransferQueue>(AsShared()), Id, Batch]()
	{
		AsyncTask(ENamedThreads::GameThread,
		          [Weak, Id, Batch]()
		          {
			          if (const auto Self = Weak.Pin())
			          {
				          Self->CompleteSearch(Id, MoveTemp(Batch->Results));
			          }
		          });
	};
	if (Sources.IsEmpty())
	{
		auto& Failure = Batch->Results.AddDefaulted_GetRef();
		Failure.ErrorCode = TEXT("NoProvider");
		Failure.Error = TEXT("No selected catalog is available.");
		Complete();
	}
	for (int32 Index = 0; Index < Sources.Num() && !bClosed; ++Index)
	{
		Request.Listing.Provider = Sources[Index];
		auto Stop = Distribution::Execute(Player, Sources[Index], Request, {},
		                                  [Batch, Complete, Index](FModProviderResult Response)
		                                  {
			                                  Batch->Results[Index] = MoveTemp(Response);
			                                  if (--Batch->Outstanding == 0)
			                                  {
				                                  Complete();
			                                  }
		                                  });
		if (auto* Actions = Searches.Find(Id); Actions && Stop)
		{
			Actions->Add(MoveTemp(Stop));
		}
	}
	return Id;
}

void FTransferQueue::CompleteSearch(FGuid Id, TArray<FModProviderResult> Responses)
{
	if (!Searches.Remove(Id) || !Owner.IsValid())
	{
		return;
	}
	TArray<FModCatalogEntry> Entries;
	TArray<FModProviderResult> Failures;
	TMap<FGuid, int32> Indices;
	for (FModProviderResult& Response : Responses)
	{
		if (!Response.bSuccess)
		{
			Failures.Add(MoveTemp(Response));
			continue;
		}
		for (FModListing& Item : Response.Items)
		{
			// Results without declared identity remain distinct even if their titles match.
			if (const int32* Found = Indices.Find(Item.Guid))
			{
				Entries[*Found].Sources.Add(MoveTemp(Item));
				continue;
			}
			if (Item.Guid.IsValid())
			{
				Indices.Add(Item.Guid, Entries.Num());
			}
			auto& Entry = Entries.AddDefaulted_GetRef();
			Entry.Listing = Item;
			Entry.Sources.Add(MoveTemp(Item));
		}
	}
	Owner->OnSearchFinished.Broadcast(Id, Entries, Failures);
}

FGuid FTransferQueue::Enqueue(ULocalPlayer* Player, FModListing Listing, bool bInstall, FTransfer::FDone Done,
                              FString CachedPath, TArray<FName> AllowedProviders)
{
	if (bClosed)
	{
		if (Done)
		{
			Done(false, {}, TEXT("The download service has shut down."));
		}
		return {};
	}
	const auto Job = MakeShared<FTransfer>();
	Job->Player = Player;
	Job->bServer = !Player;
	Job->Root = Listing.Guid;
	Job->Current.Listing = MoveTemp(Listing);
	Job->Destination = MoveTemp(CachedPath);
	Job->Pins = GetPinnedVersions();
	Job->AllowedProviders = MoveTemp(AllowedProviders);
	Job->bInstall = bInstall;
	Job->Done = MoveTemp(Done);
	Jobs.Add(Job);
	Schedule();
	return Job->Id;
}

FGuid FTransferQueue::InstallCached(ULocalPlayer* Player, FGuid Id)
{
	FCachedDownload Download;
	if (!Cached.RemoveAndCopyValue(Id, Download))
	{
		return {};
	}
	return Enqueue(Player, MoveTemp(Download.Listing), true, {}, MoveTemp(Download.Path));
}

bool FTransferQueue::Discard(FGuid Id)
{
	FCachedDownload Download;
	if (!Cached.RemoveAndCopyValue(Id, Download))
	{
		return false;
	}
	RemoveStagingFile(Download.Path);
	return true;
}

FTransferQueue::FJob FTransferQueue::Find(FGuid Id) const
{
	const auto* Result = Jobs.FindByPredicate([Id](const FJob& Job) { return Job->Id == Id; });
	return Result ? *Result : nullptr;
}

bool FTransferQueue::SetPriority(FGuid Id, int32 Value)
{
	const FJob Job = Find(Id);
	if (!Job || Active == Job)
	{
		return false;
	}
	Job->Priority = Value;
	return true;
}

bool FTransferQueue::Pause(FGuid Id)
{
	const FJob Job = Find(Id);
	if (!Job || Job->bPaused || Job->bCommitting || Job->bInspecting || (Active == Job && !Job->Cancel))
	{
		return false;
	}
	Job->bPaused = true;
	if (Active == Job)
	{
		++Job->Generation;
		Active.Reset();
		auto Stop = MoveTemp(Job->Cancel);
		Stop();
		// A paused transfer keeps its private path so providers can resume the same release.
		Schedule();
	}
	return true;
}

bool FTransferQueue::Resume(FGuid Id)
{
	const FJob Job = Find(Id);
	if (!Job || !Job->bPaused)
	{
		return false;
	}
	Job->bPaused = false;
	Schedule();
	return true;
}

bool FTransferQueue::Cancel(FGuid Id)
{
	const FJob Job = Find(Id);
	if (!Job || Job->bCommitting)
	{
		return false;
	}
	FModProviderResult Response;
	Response.ErrorCode = TEXT("Cancelled");
	Response.Error = TEXT("Download cancelled.");
	Finish(Job, MoveTemp(Response));
	return true;
}

void FTransferQueue::Shutdown()
{
	bClosed = true;
	Owner.Reset();
	auto Batches = MoveTemp(Searches);
	for (auto& Batch : Batches)
	{
		for (auto& Stop : Batch.Value)
		{
			Stop();
		}
	}
	const auto Snapshot = Jobs;
	for (const FJob& Job : Snapshot)
	{
		Cancel(Job->Id);
	}
	for (const auto& Entry : Cached)
	{
		RemoveStagingFile(Entry.Value.Path);
	}
	Cached.Reset();
}

void FTransferQueue::Schedule()
{
	if (Active || bClosed || bScheduled)
	{
		return;
	}
	bScheduled = true;
	AsyncTask(ENamedThreads::GameThread,
	          [Weak = TWeakPtr<FTransferQueue>(AsShared())]()
	          {
		          if (const auto Self = Weak.Pin())
		          {
			          Self->bScheduled = false;
			          Self->Pump();
		          }
	          });
}

void FTransferQueue::Reject(FName Code, FString Message)
{
	FModProviderResult Response;
	Response.ErrorCode = Code;
	Response.Error = MoveTemp(Message);
	Finish(Active, MoveTemp(Response));
}

void FTransferQueue::Finish(FJob Job, FModProviderResult Result, FModInstallation Installation)
{
	if (!Job || !Jobs.Remove(Job))
	{
		return;
	}
	++Job->Generation;
	if (Job == Active)
	{
		Active.Reset();
	}
	if (auto Stop = MoveTemp(Job->Cancel))
	{
		Stop();
	}
	if (Job->Done)
	{
		Job->Done(Result.bSuccess, Installation, Result.Error);
	}
	if (Owner.IsValid())
	{
		Owner->OnDownloadFinished.Broadcast(Job->Id, Result, Installation);
	}
	Schedule();
}
} // namespace Mod::Management

void UModAcquisitionSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Queue = MakeShared<Mod::Management::FTransferQueue>(*this);
}

void UModAcquisitionSubsystem::Deinitialize()
{
	Queue->Shutdown();
	Queue.Reset();
	Super::Deinitialize();
}

FGuid UModAcquisitionSubsystem::SearchMods(ULocalPlayer* Player, const FModProviderRequest& Query)
{
	return Queue ? Queue->Search(Player, Query) : FGuid();
}

FGuid UModAcquisitionSubsystem::DownloadMod(FGuid Guid)
{
	FModListing Listing;
	Listing.Guid = Guid;
	return DownloadFrom(GetGameInstance()->GetFirstGamePlayer(), Listing);
}

FGuid UModAcquisitionSubsystem::DownloadFrom(ULocalPlayer* Player, const FModListing& Listing)
{
	const bool bInstall = Mod::Distribution::GetSettings().bAutoInstallAfterDownload;
	return Queue ? Queue->Enqueue(Player, Listing, bInstall, {}) : FGuid();
}

TArray<FGuid> UModAcquisitionSubsystem::DownloadBatch(ULocalPlayer* Player, const TArray<FModListing>& Listings)
{
	TArray<FGuid> Ids;
	Ids.Reserve(Listings.Num());
	for (const FModListing& Listing : Listings)
	{
		Ids.Add(DownloadFrom(Player, Listing));
	}
	return Ids;
}

FGuid UModAcquisitionSubsystem::Acquire(ULocalPlayer* Player, const FModListing& Listing,
                                        TFunction<void(bool, FModInstallation, FString)> Done)
{
	if (!Queue)
	{
		if (Done)
		{
			Done(false, {}, TEXT("Download queue is unavailable."));
		}
		return {};
	}
	return Queue->Enqueue(Player, Listing, true, MoveTemp(Done));
}

FGuid UModAcquisitionSubsystem::AcquireRestricted(ULocalPlayer* Player, const FModListing& Listing,
                                                  const TArray<FName>& AllowedProviders,
                                                  TFunction<void(bool, FModInstallation, FString)> Done)
{
	if (!Queue || AllowedProviders.IsEmpty())
	{
		if (Done)
		{
			Done(false, {}, TEXT("No authorized download route is available."));
		}
		return {};
	}
	return Queue->Enqueue(Player, Listing, true, MoveTemp(Done), {}, AllowedProviders);
}

FGuid UModAcquisitionSubsystem::InstallCachedMod(ULocalPlayer* Player, FGuid DownloadId)
{
	return Queue ? Queue->InstallCached(Player, DownloadId) : FGuid();
}

bool UModAcquisitionSubsystem::DiscardDownload(FGuid DownloadId)
{
	return Queue && Queue->Discard(DownloadId);
}

bool UModAcquisitionSubsystem::SetDownloadPriority(FGuid TaskId, int32 Priority)
{
	return Queue && Queue->SetPriority(TaskId, Priority);
}

bool UModAcquisitionSubsystem::PauseDownload(FGuid TaskId)
{
	return Queue && Queue->Pause(TaskId);
}

bool UModAcquisitionSubsystem::ResumeDownload(FGuid TaskId)
{
	return Queue && Queue->Resume(TaskId);
}

bool UModAcquisitionSubsystem::CancelDownload(FGuid TaskId)
{
	return Queue && Queue->Cancel(TaskId);
}
