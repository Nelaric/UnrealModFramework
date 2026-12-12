// Copyright (c) 2026 Nelaric Contributors
/** @file ModMultiplayerSubsystem.cpp
 * @brief Serial game-thread acquisition, profile activation and unattended
 * server startup.
 */
#include "ModMultiplayerSubsystem.h"

#include "Containers/Set.h"
#include "Containers/Ticker.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Logging/LogMacros.h"
#include "Misc/ConfigCacheIni.h"
#include "ModGameConfig.h"
#include "ModAcquisitionSubsystem.h"
#include "ModDistributionSettings.h"
#include "ModManagementSubsystem.h"
#include "ModProfiles.h"
#include "ModUpdatesSubsystem.h"
#include "Subsystems/SubsystemCollection.h"
#include "UObject/Class.h"

DEFINE_LOG_CATEGORY_STATIC(LogModMultiplayer, Log, All);

namespace Mod::Management
{
/** @brief One game-thread job. Only one root acquisition can be outstanding
 * at a time.
 * @details The ticker advances between requests, including after inline
 * failures. The acquisition service owns provider routing for dependencies
 * and all installation I/O.
 */
struct FMultiplayerSync : TSharedFromThis<FMultiplayerSync>
{
	FTSTicker::FDelegateHandle Ticker;
	TWeakObjectPtr<ULocalPlayer> Player;
	TWeakObjectPtr<UModAcquisitionSubsystem> Acquisition;
	TWeakObjectPtr<UModUpdatesSubsystem> Updates;
	EModMultiplayerRole Role = EModMultiplayerRole::Client;
	FModMultiplayerReport Plan;
	TArray<FModMultiplayerEntry> Downloads;
	TSet<FGuid> UpdateRequests;
	FGuid Transfer;
	int32 NextDownload = 0;
	int32 NextProvider = 0;
	FString Error;
	FString ActionError;
	bool bWithPlayer = false;
	bool bServerConfig = false;
	bool bIncludeOptional = false;
	bool bStarted = false;
	bool bWaiting = false;
	bool bUpdated = false;
	bool bApplying = false;
	bool bCancelled = false;
	bool bRestartRequired = false;
	bool bInvalidResult = false;

	bool Wants(const FModMultiplayerDifference& Difference) const
	{
		return Difference.bBlocking ||
		       (bIncludeOptional && Difference.Mod.Requirement == EModMultiplayerRequirement::Optional &&
		        Difference.Issue != EModMultiplayerIssue::Extra);
	}

	void RecordFailure(const FString& Message)
	{
		if (Error.IsEmpty())
		{
			Error = Message;
		}
	}

	// Ask the existing release service only about managed, unpinned, server-side requirements.
	// Passing an empty list to that service means all installations, so skip it explicitly.
	void StartServerUpdates()
	{
		const auto Settings = Distribution::GetSettings();
		if (!Updates.IsValid() || !Settings.bEnableUpdateCheck || Plan.Providers.IsEmpty())
		{
			return;
		}

		TSet<FGuid> Floating;
		for (const auto& Entry : Plan.Manifest.Mods)
		{
			if (Entry.Version.IsEmpty() && (Entry.Requirement == EModMultiplayerRequirement::Required ||
			                                Entry.Requirement == EModMultiplayerRequirement::ServerOnly))
			{
				Floating.Add(Entry.Guid);
			}
		}
		const auto Pins = GetPinnedVersions();
		TArray<FGuid> Eligible;
		for (const auto& Item : GetInstallations())
		{
			if (!Floating.Contains(Item.Guid) || Pins.Contains(Item.Guid) || !Item.bManaged)
			{
				continue;
			}
			// The update scheduler selects the installed origin. Exclude ambiguous origins
			// when even one managed version is outside this server's permitted sources.
			if (!Plan.Providers.Contains(Item.Provider))
			{
				Floating.Remove(Item.Guid);
				Eligible.Remove(Item.Guid);
				continue;
			}
			Eligible.AddUnique(Item.Guid);
		}
		if (Eligible.IsEmpty())
		{
			return;
		}
		if (!Settings.bEnableAutoUpdate)
		{
			Updates->CheckForUpdates(nullptr, Eligible);
			return;
		}
		for (const FGuid& Request : Updates->UpdateMods(nullptr, Eligible))
		{
			UpdateRequests.Add(Request);
		}
	}

	void Prepare()
	{
		bStarted = true;
		for (const auto& Difference : Plan.Differences)
		{
			if (Wants(Difference) && Difference.bNeedsDownload)
			{
				Downloads.Add(Difference.Mod);
			}
		}
		if (bServerConfig)
		{
			StartServerUpdates();
		}
		if (!Downloads.IsEmpty() && Plan.Providers.IsEmpty())
		{
			RecordFailure(TEXT("No locally enabled download provider satisfies the Mod source restrictions."));
			Downloads.Reset();
		}
	}

	void Acquired(bool bSuccess, const FModInstallation& Installed, const FString& Reason)
	{
		Transfer.Invalidate();
		bWaiting = false;
		if (bCancelled)
		{
			return;
		}

		const auto& Target = Downloads[NextDownload];
		if (bSuccess)
		{
			// An asynchronous result must still identify the requested release and local route.
			if (Installed.Guid != Target.Guid || Installed.Provider != Plan.Providers[NextProvider] ||
			    (!Target.Version.IsEmpty() && Installed.Version != Target.Version))
			{
				bInvalidResult = true;
				RecordFailure(TEXT("The installed Mod does not match its synchronization request."));
				NextDownload = Downloads.Num();
				return;
			}
		}
		else
		{
			if (++NextProvider < Plan.Providers.Num())
			{
				return;
			}
			const FString& Detail = ActionError.IsEmpty() ? Reason : ActionError;
			RecordFailure(FString::Printf(TEXT("Could not acquire Mod %s. %s"), *Target.Guid.ToString(), *Detail));
		}
		++NextDownload;
		NextProvider = 0;
	}

	void StartTransfer()
	{
		if (!Acquisition.IsValid() || (bWithPlayer && !Player.IsValid()))
		{
			RecordFailure(TEXT("The Mod acquisition session is no longer available."));
			NextDownload = Downloads.Num();
			return;
		}

		const auto& Entry = Downloads[NextDownload];
		// A prior root can have installed this requirement as a dependency.
		const auto Pins = GetPinnedVersions();
		const FString Version = Entry.Version.IsEmpty() ? Pins.FindRef(Entry.Guid) : Entry.Version;
		if (GetInstallations().ContainsByPredicate(
		        [&](const FModInstallation& Item)
		        { return Item.Guid == Entry.Guid && (Version.IsEmpty() || Item.Version == Version); }))
		{
			++NextDownload;
			NextProvider = 0;
			return;
		}

		// Never copy a peer listing into the queue. Only the GUID and validated version cross
		// the wire. The configured provider must resolve its own item and download location.
		FModListing Listing;
		Listing.Guid = Entry.Guid;
		Listing.Version = Version;
		Listing.Provider = Plan.Providers[NextProvider];
		ActionError.Reset();
		bWaiting = true;
		const TWeakPtr<FMultiplayerSync> Weak = AsShared();
		const FGuid Id =
		    Acquisition->AcquireRestricted(Player.Get(), Listing, Plan.Providers,
		                                   [Weak](bool bSuccess, FModInstallation Installed, FString Detail)
		                                   {
			                                   if (const auto Job = Weak.Pin())
			                                   {
				                                   Job->Acquired(bSuccess, Installed, Detail);
			                                   }
		                                   });
		if (bWaiting)
		{
			Transfer = Id;
		}
	}

	void Cancel()
	{
		bCancelled = true;
		if (Transfer.IsValid() && Acquisition.IsValid())
		{
			Acquisition->CancelDownload(Transfer);
		}
		if (Updates.IsValid())
		{
			// Cancellation can synchronously deliver a terminal update and mutate the set.
			for (const FGuid& Id : UpdateRequests.Array())
			{
				Updates->CancelRequest(nullptr, Id);
			}
		}
	}

	bool AcceptActivation(const FModManagementResult& Result)
	{
		if (Result.Status == EModManagementStatus::PendingRestart)
		{
			bRestartRequired = true;
			return true;
		}
		if (Result.Status != EModManagementStatus::Success)
		{
			RecordFailure(Result.Message.IsEmpty() ? TEXT("Mod activation failed.") : Result.Message);
			return false;
		}
		return true;
	}

	bool Activate(UModManagementSubsystem& Management, const FModMultiplayerReport& Current)
	{
		if (!bUpdated && !Current.Differences.ContainsByPredicate(
		                     [this](const auto& Difference)
		                     { return Wants(Difference) && Difference.Issue == EModMultiplayerIssue::Inactive; }))
		{
			return false;
		}
		bApplying = true;
		TArray<FGuid> Enable;
		TMap<FGuid, FString> Selected;
		for (const auto& Installation : GetSelectedInstallations())
		{
			Selected.Add(Installation.Guid, Installation.Version);
		}
		for (const auto& Difference : Current.Differences)
		{
			if (!Wants(Difference) || Difference.Issue != EModMultiplayerIssue::Inactive)
			{
				continue;
			}

			const auto& Target = Difference.Mod;
			// Prefer the automatic selection. Pin only to disambiguate installed releases,
			// leaving any pre-existing user or host lock intact.
			if (!Target.Version.IsEmpty() && Difference.InstalledVersions.Num() > 1 &&
			    Difference.PinnedVersion.IsEmpty() && Selected.FindRef(Target.Guid) != Target.Version)
			{
				const FModManagementResult Result = Management.PinVersion(Target.Guid, Target.Version);
				// Profile notifications can tear down the game instance before PinVersion returns.
				if (bCancelled)
				{
					return true;
				}
				if (!AcceptActivation(Result))
				{
					continue;
				}
			}
			Enable.Add(Target.Guid);
		}
		if (!Enable.IsEmpty())
		{
			AcceptActivation(Management.SetModsEnabled(Enable, true));
		}
		else if (bUpdated)
		{
			AcceptActivation(Management.ApplyChanges());
		}
		return true;
	}

	void CompleteReport(FModMultiplayerReport& Report) const
	{
		// Legacy save rows are local diagnostics and cannot appear in the portable manifest.
		for (const auto& Difference : Plan.Differences)
		{
			if (Difference.Issue == EModMultiplayerIssue::LegacyMissing)
			{
				Report.Differences.Add(Difference);
				if (Difference.bBlocking)
				{
					Report.bReady = false;
				}
			}
		}

		Report.bRestartRequired |= bRestartRequired;
		if (!Error.IsEmpty())
		{
			Report.Error = Error;
		}
		if (bCancelled)
		{
			Report.Error = TEXT("Mod synchronization cancelled.");
		}
		if (bCancelled || bInvalidResult || Report.bRestartRequired)
		{
			Report.bReady = false;
		}
	}
};
} // namespace Mod::Management

void UModMultiplayerSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Collection.InitializeDependency<UModManagementSubsystem>();
	Collection.InitializeDependency<UModAcquisitionSubsystem>();
	bInitialized = true;

	if (!GetGameInstance()->IsDedicatedServerInstance() || !Mod::Distribution::GetSettings().bEnableMultiplayerSync)
	{
		return;
	}
	FString Path;
	TArray<FString> Lines;
	GConfig->GetString(TEXT("ModManagement"), TEXT("ServerManifest"), Path, Mod::GameModIni());
	GConfig->GetArray(TEXT("ModManagement"), TEXT("ServerMods"), Lines, Mod::GameModIni());
	if (Path.IsEmpty() && Lines.IsEmpty())
	{
		return;
	}

	Collection.InitializeDependency<UModUpdatesSubsystem>();
	FString Error;
	if (!SynchronizeServer(Error))
	{
		LastReport.Error = Error;
		UE_LOG(LogModMultiplayer, Error, TEXT("Server Mod startup failed. %s"), *Error);
	}
}

void UModMultiplayerSubsystem::Deinitialize()
{
	bInitialized = false;
	if (const auto Job = MoveTemp(Active))
	{
		FTSTicker::GetCoreTicker().RemoveTicker(Job->Ticker);
		if (Job->Acquisition.IsValid())
		{
			Job->Acquisition->OnDownloadActionRequired.RemoveDynamic(this, &ThisClass::HandleDownloadAction);
		}
		if (Job->Updates.IsValid())
		{
			Job->Updates->OnUpdateFinished.RemoveDynamic(this, &ThisClass::HandleServerUpdate);
		}
		Job->Cancel();
	}
	Super::Deinitialize();
}

bool UModMultiplayerSubsystem::IsSyncing() const
{
	return Active.IsValid();
}

FModMultiplayerReport UModMultiplayerSubsystem::GetLastSyncReport() const
{
	return LastReport;
}

bool UModMultiplayerSubsystem::Synchronize(ULocalPlayer* Player, const FModMultiplayerManifest& Manifest,
                                           EModMultiplayerRole Role, bool bIncludeOptional, FString& Error)
{
	return BeginSync(Player, Preflight(Manifest, Role), Role, bIncludeOptional, Error);
}

bool UModMultiplayerSubsystem::RestoreSave(ULocalPlayer* Player, const FString& Source, bool bIncludeOptional,
                                           FString& Error)
{
	return BeginSync(Player, PreflightSave(Source), EModMultiplayerRole::Client, bIncludeOptional, Error);
}

bool UModMultiplayerSubsystem::SynchronizeServer(FString& Error)
{
	if (!Mod::Distribution::GetSettings().bEnableMultiplayerSync)
	{
		Error = TEXT("Multiplayer Mod synchronization is disabled.");
		return false;
	}

	FModMultiplayerReport Report;
	if (!ReadServerManifest(Report.Manifest, Error))
	{
		return false;
	}
	if (Report.Manifest.Mods.IsEmpty())
	{
		Error = TEXT("No server Mods are configured.");
		return false;
	}

	// Initial discovery runs during engine startup. Compare against mounts on the first
	// game tick, after subsystem construction and the loader's startup callbacks.
	if (!BeginSync(nullptr, MoveTemp(Report), EModMultiplayerRole::Server, false, Error))
	{
		return false;
	}
	Active->bServerConfig = true;
	Active->Updates = GetGameInstance()->GetSubsystem<UModUpdatesSubsystem>();
	if (Active->Updates.IsValid())
	{
		Active->Updates->OnUpdateFinished.AddDynamic(this, &ThisClass::HandleServerUpdate);
	}
	return true;
}

bool UModMultiplayerSubsystem::BeginSync(ULocalPlayer* Player, FModMultiplayerReport Report, EModMultiplayerRole Role,
                                         bool bIncludeOptional, FString& Error)
{
	if (!Report.Error.IsEmpty())
	{
		Error = MoveTemp(Report.Error);
		return false;
	}
	if (!bInitialized || Active)
	{
		Error = TEXT("Mod synchronization is unavailable or already running.");
		return false;
	}
	if (Player && (!IsValid(Player) || Player->GetGameInstance() != GetGameInstance()))
	{
		Error = TEXT("The synchronization player must belong to this game instance.");
		return false;
	}

	Error.Reset();
	Active = MakeShared<Mod::Management::FMultiplayerSync>();
	Active->Role = Role;
	Active->Player = Player;
	Active->bWithPlayer = Player != nullptr;
	Active->bIncludeOptional = bIncludeOptional;
	Active->Plan = MoveTemp(Report);
	Active->Acquisition = GetGameInstance()->GetSubsystem<UModAcquisitionSubsystem>();
	if (!Player && Active->Acquisition.IsValid())
	{
		Active->Acquisition->OnDownloadActionRequired.AddDynamic(this, &ThisClass::HandleDownloadAction);
	}
	Active->Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &ThisClass::TickSync));
	return true;
}

bool UModMultiplayerSubsystem::CancelSync()
{
	const auto Job = Active;
	if (!Job || Job->bCancelled || Job->bApplying)
	{
		return false;
	}
	Job->Cancel();
	return true;
}

void UModMultiplayerSubsystem::HandleDownloadAction(FGuid RequestId, FName Provider, const FModProviderResult& Reason)
{
	const auto Job = Active;
	if (Job && Job->Transfer == RequestId && Job->Acquisition.IsValid())
	{
		Job->ActionError =
		    FString::Printf(TEXT("Provider %s requires user interaction. %s"), *Provider.ToString(), *Reason.Error);
		Job->Acquisition->CancelDownload(RequestId);
	}
}

void UModMultiplayerSubsystem::HandleServerUpdate(ULocalPlayer* Player, const FModUpdateResult& Result)
{
	if (Player || !Active || !Active->UpdateRequests.Remove(Result.RequestId))
	{
		return;
	}

	// Failure to refresh a floating release does not invalidate an already usable installation.
	if (!Result.Result.bSuccess)
	{
		UE_LOG(LogModMultiplayer, Warning, TEXT("Server Mod update failed for %s. %s"), *Result.ModGuid.ToString(),
		       *Result.Result.Error);
	}
	else if (Result.Installation.Guid.IsValid())
	{
		Active->bUpdated = true;
	}
}

bool UModMultiplayerSubsystem::TickSync(float DeltaTime)
{
	const auto Job = Active;
	if (!Job)
	{
		return false;
	}
	if (!Job->bStarted && !Job->bCancelled)
	{
		if (Job->bServerConfig)
		{
			Job->Plan = Preflight(Job->Plan.Manifest, Job->Role);
		}
		if (Job->Plan.Error.IsEmpty())
		{
			Job->Prepare();
		}
	}
	if (Active != Job)
	{
		return false;
	}
	if (!Job->bCancelled && (Job->bWaiting || !Job->UpdateRequests.IsEmpty()))
	{
		return true;
	}
	if (!Job->bCancelled && Job->NextDownload < Job->Downloads.Num())
	{
		Job->StartTransfer();
		return Active == Job;
	}

	FModMultiplayerReport Report = Job->Plan;
	if (Report.Error.IsEmpty())
	{
		// Installation and profile listeners can change selection between acquisitions.
		// Reconcile against current locks before mutation, then publish actual mounted state.
		Report = InspectLocal(Job->Plan.Manifest, Job->Role);
		if (Active != Job)
		{
			return false;
		}
		if (!Job->bCancelled && !Job->bInvalidResult && Report.Error.IsEmpty() &&
		    Job->Activate(*GetGameInstance()->GetSubsystem<UModManagementSubsystem>(), Report))
		{
			if (Active != Job)
			{
				return false;
			}
			Report = InspectLocal(Job->Plan.Manifest, Job->Role);
		}
	}
	if (Active != Job)
	{
		return false;
	}
	Job->CompleteReport(Report);

	if (Job->Acquisition.IsValid() && !Job->bWithPlayer)
	{
		Job->Acquisition->OnDownloadActionRequired.RemoveDynamic(this, &ThisClass::HandleDownloadAction);
	}
	if (Job->Updates.IsValid())
	{
		Job->Updates->OnUpdateFinished.RemoveDynamic(this, &ThisClass::HandleServerUpdate);
	}
	if (Job->bServerConfig && !Report.bReady)
	{
		UE_LOG(LogModMultiplayer, Warning, TEXT("Server Mods are not ready. Restart required %s. %s"),
		       Report.bRestartRequired ? TEXT("yes") : TEXT("no"), *Report.Error);
		for (const auto& Difference : Report.Differences)
		{
			if (Difference.bBlocking)
			{
				UE_LOG(LogModMultiplayer, Warning, TEXT("Mod %s requires %s, mounted %s. %s"),
				       *Difference.Mod.Guid.ToString(), *Difference.Mod.Version, *Difference.LoadedVersion,
				       *UEnum::GetValueAsString(Difference.Issue));
			}
		}
	}

	// A listener can immediately start a new operation. Keep this event's payload on the stack.
	LastReport = Report;
	Active.Reset();
	OnSyncFinished.Broadcast(Report);
	return false;
}
