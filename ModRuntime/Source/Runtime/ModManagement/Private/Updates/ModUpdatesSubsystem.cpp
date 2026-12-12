// Copyright (c) 2026 Nelaric Contributors
/** @file ModUpdatesSubsystem.cpp
 * @brief Routes ModManagement requests to live player sessions and drives automatic polling.
 * @details A core ticker survives world travel. No game interaction is needed to start polling.
 */
#include "ModUpdatesSubsystem.h"

#include "Containers/Ticker.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "HAL/PlatformTime.h"
#include "ModAcquisitionSubsystem.h"
#include "ModProfiles.h"
#include "Updates/ModUpdateSession.h"

namespace Mod::Management
{
/** @brief Owns the update sessions of one game instance.
 * @details Copies session references before dispatch. Event handlers can remove players or shut down the instance.
 */
class FUpdateScheduler : public TSharedFromThis<FUpdateScheduler>
{
public:
	explicit FUpdateScheduler(UModUpdatesSubsystem* InOwner) : Owner(InOwner)
	{
	}

	void Start()
	{
		InventoryHandle = OnInstallationsChanged().AddSP(AsShared(), &FUpdateScheduler::InventoryChanged);
		Owner->GetGameInstance()->OnLocalPlayerRemovedEvent.AddSP(AsShared(), &FUpdateScheduler::PlayerRemoved);
		Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateSP(AsShared(), &FUpdateScheduler::Tick),
		                                             0.25f);
		InventoryChanged();
	}

	void Stop()
	{
		FTSTicker::RemoveTicker(Ticker);
		OnInstallationsChanged().Remove(InventoryHandle);
		if (Owner.IsValid())
		{
			Owner->GetGameInstance()->OnLocalPlayerRemovedEvent.RemoveAll(this);
		}
		Owner.Reset();
		auto Detached = MoveTemp(Sessions);
		for (const auto& Session : Detached)
		{
			Session->Retire();
		}
	}

	// A read never creates another player's scope or dispatches a request.
	TArray<TSharedPtr<FUpdateSession>> Find(ULocalPlayer* Player, FName Provider = NAME_None) const
	{
		TArray<TSharedPtr<FUpdateSession>> Matches;
		const auto Snapshot = Sessions;
		for (const auto& Session : Snapshot)
		{
			if (Session->Matches(Player, Provider))
			{
				Matches.Add(Session);
			}
		}
		return Matches;
	}

	TArray<TSharedPtr<FUpdateSession>> Resolve(ULocalPlayer* Player, FName Provider = NAME_None)
	{
		if (!Owner.IsValid())
		{
			return {};
		}
		const UGameInstance* Game = Owner->GetGameInstance();
		if (Player ? !IsValid(Player) || !Game->GetLocalPlayers().Contains(Player) : !Game->IsDedicatedServerInstance())
		{
			return {};
		}

		const TArray<FName> Routes = Distribution::GetEnabledProviders();
		if (!Routes.IsEmpty() && !bInventoryReady)
		{
			InventoryChanged();
		}
		TArray<TSharedPtr<FUpdateSession>> Matches;
		for (FName Route : Routes)
		{
			if (!Provider.IsNone() && Provider != Route)
			{
				continue;
			}
			const auto Existing = Find(Player, Route);
			if (!Existing.IsEmpty())
			{
				Matches.Add(Existing[0]);
				continue;
			}

			FModProviderSession Account;
			if (Distribution::GetSession(Player, Route, Account) && Owner.IsValid())
			{
				const auto Session = MakeShared<FUpdateSession>(Owner.Get(), Player, Account, Inventory);
				Sessions.Add(Session);
				Matches.Add(Session);
			}
		}
		return Matches;
	}

	FGuid Submit(ULocalPlayer* Player, EModUpdateOperation Operation, const FModListing& Listing)
	{
		if (!Listing.Guid.IsValid())
		{
			return {};
		}

		const auto Available = Resolve(Player);
		FModListing Target;
		Target.Guid = Listing.Guid;
		Target.Provider = Listing.Provider;
		Target.ItemId = Listing.ItemId;
		if (Operation == EModUpdateOperation::InstallAndSubscribe)
		{
			Target.Version = Listing.Version;
		}
		// Never attach a catalog ID from one provider to another route.
		if (const FModInstallation* Local = Inventory->Installed.Find(Listing.Guid); Local && !Local->Provider.IsNone())
		{
			if (Target.Provider.IsNone() || Operation == EModUpdateOperation::VersionHistory)
			{
				Target.Provider = Local->Provider;
				Target.ItemId = Local->ItemId;
			}
			else if (Target.Provider == Local->Provider && Target.ItemId.IsEmpty())
			{
				Target.ItemId = Local->ItemId;
			}
		}
		if (Target.Provider.IsNone())
		{
			Target.Provider = Distribution::GetSettings().DefaultProvider;
		}
		for (const auto& Session : Available)
		{
			if (Session->Account.Provider != Target.Provider)
			{
				continue;
			}
			if (Target.ItemId.IsEmpty())
			{
				if (const FModListing* Known = Session->Subscriptions.Find(Target.Guid))
				{
					Target.ItemId = Known->ItemId;
				}
			}
			FUpdateRequest Request;
			Request.Operation = Operation;
			// Permission to restore is based on the state at the user's
			// request. A deletion during a slow provider call takes priority.
			Request.bRestore = Operation == EModUpdateOperation::Subscribe &&
			                   !Inventory->Installed.Contains(Target.Guid) && Inventory->HasSeen(Target.Guid, {});
			Request.Target = MoveTemp(Target);
			return Session->Enqueue(MoveTemp(Request));
		}
		return {};
	}

	TArray<FGuid> QueueInstalled(ULocalPlayer* Player, EModUpdateOperation Operation, const TArray<FGuid>& Guids)
	{
		TArray<FGuid> Ids;
		for (const auto& Session : Resolve(Player))
		{
			Ids.Append(Session->QueueInstalled(Operation, Guids, false));
		}
		return Ids;
	}

	TArray<FModListing> AvailableUpdates(ULocalPlayer* Player) const
	{
		TArray<FModListing> Releases;
		if (!Distribution::GetSettings().bEnableUpdateCheck)
		{
			return Releases;
		}
		const TMap<FGuid, FString> Pins = GetPinnedVersions();
		for (const auto& Session : Find(Player))
		{
			for (const auto& Pair : Session->Updates)
			{
				const FModInstallation* Local = Inventory->Installed.Find(Pair.Key);
				if (Local && Local->bManaged && Local->Provider == Pair.Value.Provider &&
				    (Local->ItemId.IsEmpty() || Local->ItemId.Equals(Pair.Value.ItemId, ESearchCase::CaseSensitive)) &&
				    !Pins.Contains(Pair.Key) && IsNewerRelease(Pair.Value.Version, Local->Version))
				{
					Releases.Add(Pair.Value);
				}
			}
		}
		return Releases;
	}

	void AcquisitionFinished(FGuid Id, const FModProviderResult& Result)
	{
		const auto Snapshot = Sessions;
		for (const auto& Session : Snapshot)
		{
			Session->HandleTransferResult(Id, Result);
		}
	}

private:
	void InventoryChanged()
	{
		if (Distribution::GetSettings().bEnablePlatformDownloads)
		{
			Inventory->Refresh();
			bInventoryReady = true;
		}
	}

	void PlayerRemoved(ULocalPlayer* Player)
	{
		const auto Snapshot = Sessions;
		for (const auto& Session : Snapshot)
		{
			if (!Session->IsCurrent() || Session->Matches(Player, NAME_None))
			{
				Sessions.RemoveSingle(Session);
				Session->Retire();
			}
		}
	}

	bool Tick(float)
	{
		if (!Owner.IsValid())
		{
			return false;
		}
		const double Now = FPlatformTime::Seconds();
		if (Sessions.IsEmpty() && Now < NextDiscovery)
		{
			return true;
		}
		const FModDistributionSettings Settings = Distribution::GetSettings();
		if (!Settings.bEnablePlatformDownloads)
		{
			bInventoryReady = false;
		}
		if (Now >= NextDiscovery)
		{
			NextDiscovery = Now + 2.0;
			if (Settings.bEnablePlatformDownloads)
			{
				const UGameInstance* Game = Owner->GetGameInstance();
				if (Game->IsDedicatedServerInstance())
				{
					Resolve(nullptr);
				}
				const auto Players = Game->GetLocalPlayers();
				for (ULocalPlayer* Player : Players)
				{
					Resolve(Player);
				}
			}
		}

		const auto Snapshot = Sessions;
		for (const auto& Session : Snapshot)
		{
			if (!Settings.bEnablePlatformDownloads || !Session->IsCurrent())
			{
				Sessions.RemoveSingle(Session);
				Session->Retire();
				continue;
			}
			Session->Tick(Now, Settings);
		}
		return Owner.IsValid();
	}

	TWeakObjectPtr<UModUpdatesSubsystem> Owner;
	TSharedRef<FUpdateInventory> Inventory = MakeShared<FUpdateInventory>();
	TArray<TSharedPtr<FUpdateSession>> Sessions;
	FDelegateHandle InventoryHandle;
	FTSTicker::FDelegateHandle Ticker;
	double NextDiscovery = 0.0;
	bool bInventoryReady = false;
};
} // namespace Mod::Management

void UModUpdatesSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Collection.InitializeDependency<UModAcquisitionSubsystem>();
	if (UModAcquisitionSubsystem* Acquisition = GetGameInstance()->GetSubsystem<UModAcquisitionSubsystem>())
	{
		Acquisition->OnDownloadFinished.AddDynamic(this, &UModUpdatesSubsystem::OnAcquisitionFinished);
	}
	Scheduler = MakeShared<Mod::Management::FUpdateScheduler>(this);
	Scheduler->Start();
}

void UModUpdatesSubsystem::Deinitialize()
{
	if (UModAcquisitionSubsystem* Acquisition = GetGameInstance()->GetSubsystem<UModAcquisitionSubsystem>())
	{
		Acquisition->OnDownloadFinished.RemoveDynamic(this, &UModUpdatesSubsystem::OnAcquisitionFinished);
	}
	if (Scheduler)
	{
		Scheduler->Stop();
		Scheduler.Reset();
	}
	Super::Deinitialize();
}

void UModUpdatesSubsystem::OnAcquisitionFinished(FGuid RequestId, const FModProviderResult& Result,
                                                const FModInstallation& Installation)
{
	if (Scheduler && !Result.bSuccess)
	{
		Scheduler->AcquisitionFinished(RequestId, Result);
	}
}

FGuid UModUpdatesSubsystem::InstallAndSubscribe(ULocalPlayer* Player, const FModListing& Listing)
{
	return Scheduler ? Scheduler->Submit(Player, EModUpdateOperation::InstallAndSubscribe, Listing) : FGuid();
}

FGuid UModUpdatesSubsystem::Subscribe(ULocalPlayer* Player, const FModListing& Listing)
{
	return Scheduler ? Scheduler->Submit(Player, EModUpdateOperation::Subscribe, Listing) : FGuid();
}

FGuid UModUpdatesSubsystem::Unsubscribe(ULocalPlayer* Player, const FModListing& Listing)
{
	return Scheduler ? Scheduler->Submit(Player, EModUpdateOperation::Unsubscribe, Listing) : FGuid();
}

TArray<FGuid> UModUpdatesSubsystem::SyncSubscriptions(ULocalPlayer* Player, FName Provider)
{
	TArray<FGuid> Ids;
	if (Scheduler)
	{
		for (const auto& Session : Scheduler->Resolve(Player, Provider))
		{
			if (!Mod::Distribution::Supports(Session->Account.Provider, EModProviderOperation::Subscriptions))
			{
				continue;
			}
			Mod::Management::FUpdateRequest Request;
			Request.Operation = EModUpdateOperation::SyncSubscriptions;
			const FGuid Id = Session->Enqueue(MoveTemp(Request));
			if (Id.IsValid())
			{
				Ids.Add(Id);
			}
		}
	}
	return Ids;
}

TArray<FModListing> UModUpdatesSubsystem::GetSubscriptions(ULocalPlayer* Player) const
{
	TArray<FModListing> Items;
	if (Scheduler && Mod::Distribution::GetSettings().bEnableSubscriptions)
	{
		for (const auto& Session : Scheduler->Find(Player))
		{
			for (const auto& Pair : Session->Subscriptions)
			{
				Items.Add(Pair.Value);
			}
		}
	}
	return Items;
}

TArray<FGuid> UModUpdatesSubsystem::CheckForUpdates(ULocalPlayer* Player, const TArray<FGuid>& ModGuids)
{
	return Scheduler ? Scheduler->QueueInstalled(Player, EModUpdateOperation::CheckForUpdates, ModGuids)
	                 : TArray<FGuid>();
}

TArray<FGuid> UModUpdatesSubsystem::UpdateMods(ULocalPlayer* Player, const TArray<FGuid>& ModGuids)
{
	return Scheduler ? Scheduler->QueueInstalled(Player, EModUpdateOperation::Update, ModGuids) : TArray<FGuid>();
}

TArray<FModListing> UModUpdatesSubsystem::GetAvailableUpdates(ULocalPlayer* Player) const
{
	return Scheduler ? Scheduler->AvailableUpdates(Player) : TArray<FModListing>();
}

FGuid UModUpdatesSubsystem::QueryVersionHistory(ULocalPlayer* Player, const FModListing& Listing)
{
	return Scheduler ? Scheduler->Submit(Player, EModUpdateOperation::VersionHistory, Listing) : FGuid();
}

TArray<FModUpdateResult> UModUpdatesSubsystem::GetFailedRequests(ULocalPlayer* Player) const
{
	TArray<FModUpdateResult> Results;
	if (Scheduler)
	{
		for (const auto& Session : Scheduler->Find(Player))
		{
			for (const auto& Failure : Session->Failures)
			{
				Results.Add(Failure.Outcome);
			}
		}
	}
	return Results;
}

TArray<FGuid> UModUpdatesSubsystem::RetryFailed(ULocalPlayer* Player)
{
	TArray<FGuid> Ids;
	if (Scheduler)
	{
		for (const auto& Session : Scheduler->Resolve(Player))
		{
			Ids.Append(Session->Retry(0.0));
		}
	}
	return Ids;
}

bool UModUpdatesSubsystem::CancelRequest(ULocalPlayer* Player, FGuid RequestId)
{
	if (Scheduler && RequestId.IsValid())
	{
		for (const auto& Session : Scheduler->Find(Player))
		{
			if (Session->Cancel(RequestId))
			{
				return true;
			}
		}
	}
	return false;
}

TFunction<void(const FModInstallation&)> UModUpdatesSubsystem::MakeAutoSubscribeCallback(ULocalPlayer* Player)
{
	TArray<TWeakPtr<Mod::Management::FUpdateSession>> Origins;
	if (Scheduler)
	{
		for (const auto& Session : Scheduler->Resolve(Player))
		{
			Origins.Add(Session);
		}
	}
	return [Origins = MoveTemp(Origins)](const FModInstallation& Installed)
	{
		for (const auto& Origin : Origins)
		{
			const auto Session = Origin.Pin();
			if (Session && Session->Account.Provider == Installed.Provider)
			{
				Session->FollowInstallation(Installed);
				return;
			}
		}
	};
}
