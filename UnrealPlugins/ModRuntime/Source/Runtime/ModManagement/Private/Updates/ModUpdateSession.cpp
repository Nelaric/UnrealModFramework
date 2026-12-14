// Copyright (c) 2026 Nelaric Contributors
/** @file ModUpdateSession.cpp
 * @brief Implements game-thread scheduling and account isolation for
 * ModManagement.
 * @details One provider request or acquisition runs at a time in each
 * queue.
 */
#include "Updates/ModUpdateSession.h"

#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "GameFramework/OnlineReplStructs.h"
#include "HAL/PlatformTime.h"
#include "Misc/ConfigCacheIni.h"
#include "ModAcquisitionSubsystem.h"
#include "ModPackageExtensions.h"
#include "ModProfiles.h"

namespace Mod::Management
{
namespace
{
constexpr double SubscriptionInterval = 5.0 * 60.0;
constexpr double CheckInterval = 30.0 * 60.0;
constexpr int32 MaxPending = 4096;
constexpr int32 MaxFailures = 256;

FString UpdatePlayerId(ULocalPlayer* Player)
{
	if (Player)
	{
		const FUniqueNetIdRepl Id = Player->GetPreferredUniqueNetId();
		if (Id.IsValid())
		{
			return Id.ToString();
		}
	}
	return {};
}

bool IsMutation(EModUpdateOperation Operation)
{
	return Operation == EModUpdateOperation::Subscribe || Operation == EModUpdateOperation::Unsubscribe;
}

bool SameIntent(const FUpdateRequest& A, const FUpdateRequest& B)
{
	return A.Operation == B.Operation && A.Target.Guid == B.Target.Guid && A.Target.ItemId == B.Target.ItemId &&
	       A.Target.Version == B.Target.Version;
}

bool ReplacesFailure(const FUpdateRequest& Request, const FUpdateFailure& Failure)
{
	const FUpdateRequest& Previous = Failure.Request;
	if (SameIntent(Request, Previous))
	{
		return true;
	}
	return IsMutation(Request.Operation) && Request.Target.Guid == Previous.Target.Guid &&
	       (IsMutation(Previous.Operation) || Previous.Operation == EModUpdateOperation::InstallSubscription);
}

// Retry only known transport failures. A login action
// stays visible until the game changes the account or explicitly retries.
double RetryTime(const FUpdateRequest& Request, const FModProviderResult& Result)
{
	constexpr double Delays[] = {15.0, 60.0, 300.0};
	if (Request.Attempts >= static_cast<int32>(UE_ARRAY_COUNT(Delays)) || !Result.ActionUrl.IsEmpty())
	{
		return 0.0;
	}
	const FName Code = Result.ErrorCode;
	if (Code == TEXT("Offline") || Code == TEXT("NetworkError") || Code == TEXT("ConnectionFailed") ||
	    Code == TEXT("Timeout") || Code == TEXT("RateLimited") || Code == TEXT("ServiceUnavailable"))
	{
		return FPlatformTime::Seconds() + Delays[Request.Attempts];
	}
	return 0.0;
}

FString ReleaseKey(FGuid Guid, const FString& Version)
{
	const FString Key = Guid.ToString(EGuidFormats::Digits);
	return Version.IsEmpty() ? Key : Key + TEXT(".") + Version;
}
} // namespace

FModProviderResult UpdateError(FName Code, FString Message)
{
	FModProviderResult Error;
	Error.ErrorCode = Code;
	Error.Error = MoveTemp(Message);
	return Error;
}

bool IsNewerRelease(const FString& Candidate, const FString& Current)
{
	Loader::FVersionRange Range;
	Range.Before = Candidate;
	return !Candidate.IsEmpty() && Range.Contains(Current);
}

void FUpdateInventory::Refresh()
{
	constexpr const TCHAR* Section = TEXT("ModManagement.InstallationHistory");
	constexpr const TCHAR* Key = TEXT("Observed");
	const bool bPersist = GConfig && !GGameUserSettingsIni.IsEmpty();
	if (bPersist && !bHistoryLoaded)
	{
		TArray<FString> Records;
		GConfig->GetArray(Section, Key, Records, GGameUserSettingsIni);
		for (FString& Record : Records)
		{
			Observed.Add(MoveTemp(Record));
		}
		bHistoryLoaded = true;
	}

	const int32 OriginalCount = Observed.Num();
	Installed.Reset();
	for (const FModInstallation& Local : GetInstallations())
	{
		if (!Local.Guid.IsValid())
		{
			continue;
		}

		// Keep evidence of local placement as well as managed installs.
		// Disappearance, including deletion while offline, is not consent
		// for another account to restore the same file on this device.
		Observed.Add(ReleaseKey(Local.Guid, {}));
		if (Loader::FVersionRange().Contains(Local.Version))
		{
			Observed.Add(ReleaseKey(Local.Guid, Local.Version));
		}

		const FModInstallation* Current = Installed.Find(Local.Guid);
		if (!Current || IsNewerRelease(Local.Version, Current->Version))
		{
			Installed.Add(Local.Guid, Local);
		}
	}

	if (bPersist && Observed.Num() != OriginalCount)
	{
		TArray<FString> Records = Observed.Array();
		Records.Sort();
		GConfig->SetArray(Section, Key, Records, GGameUserSettingsIni);
		GConfig->Flush(false, GGameUserSettingsIni);
	}
}

bool FUpdateInventory::HasSeen(FGuid Guid, const FString& Version) const
{
	return Observed.Contains(ReleaseKey(Guid, Version));
}

FUpdateSession::FUpdateSession(UModUpdatesSubsystem* InOwner, ULocalPlayer* InPlayer,
                               const FModProviderSession& InAccount, const TSharedRef<FUpdateInventory>& InInventory)
    : Account(InAccount), Owner(InOwner), Player(InPlayer), bServer(!InPlayer),
      PlatformUser(InPlayer ? InPlayer->GetPlatformUserId() : PLATFORMUSERID_NONE),
      LocalAccount(UpdatePlayerId(InPlayer)), Inventory(InInventory)
{
}

bool FUpdateSession::Matches(ULocalPlayer* Candidate, FName Provider) const
{
	return (Provider.IsNone() || Provider == Account.Provider) && bServer == (Candidate == nullptr) &&
	       Player.Get() == Candidate && IsCurrent();
}

bool FUpdateSession::IsCurrent() const
{
	const UModUpdatesSubsystem* Subsystem = Owner.Get();
	if (bRetired || !Subsystem)
	{
		return false;
	}
	ULocalPlayer* Local = Player.Get();
	if (!bServer && (!Local || Local->GetPlatformUserId() != PlatformUser ||
	                 !Subsystem->GetGameInstance()->GetLocalPlayers().Contains(Local) ||
	                 !LocalAccount.Equals(UpdatePlayerId(Local), ESearchCase::CaseSensitive)))
	{
		return false;
	}

	FModProviderSession Current;
	return Distribution::GetSession(Local, Account.Provider, Current) && Current.Provider == Account.Provider &&
	       Current.LoginMode == Account.LoginMode && Current.LocalUserIndex == Account.LocalUserIndex &&
	       Current.AccountId.Equals(Account.AccountId, ESearchCase::CaseSensitive) &&
	       Current.bHasAccessToken == Account.bHasAccessToken && Current.bCanRefresh == Account.bCanRefresh &&
	       (!Current.AccountId.IsEmpty() || Current.ExpiresAt == Account.ExpiresAt);
}

UModAcquisitionSubsystem* FUpdateSession::Acquisition() const
{
	return Owner.IsValid() ? Owner->GetGameInstance()->GetSubsystem<UModAcquisitionSubsystem>() : nullptr;
}

void FUpdateSession::Retire()
{
	bRetired = true;
	Pending.Reset();
	Subscriptions.Reset();
	Updates.Reset();
	Failures.Reset();
	if (Active.IsSet())
	{
		StopActive(UpdateError(TEXT("SessionChanged"), TEXT("The original player session ended.")));
	}
}

bool FUpdateSession::IsEnabled(const FUpdateRequest& Request, const FModDistributionSettings& Settings) const
{
	if (!Settings.bEnablePlatformDownloads || !Settings.EnabledProviders.Contains(Account.Provider))
	{
		return false;
	}

	const bool bSubscriptions = Settings.bEnableSubscriptions && Account.LoginMode != EModProviderLoginMode::Anonymous;
	switch (Request.Operation)
	{
	case EModUpdateOperation::InstallAndSubscribe:
	case EModUpdateOperation::Subscribe:
	case EModUpdateOperation::Unsubscribe:
		return bSubscriptions;
	case EModUpdateOperation::SyncSubscriptions:
		return bSubscriptions && Settings.bEnableSubscriptionSync;
	case EModUpdateOperation::InstallSubscription:
		return bSubscriptions && Settings.bEnableSubscriptionSync && Settings.bAutoInstallAfterDownload;
	case EModUpdateOperation::CheckForUpdates:
		return Settings.bEnableUpdateCheck;
	case EModUpdateOperation::Update:
		return Settings.bEnableUpdateCheck &&
		       (!Request.bAutomatic || (Settings.bEnableAutoUpdate && Settings.bAutoInstallAfterDownload));
	case EModUpdateOperation::VersionHistory:
		return Settings.bEnableVersionManagement;
	default:
		return false;
	}
}

bool FUpdateSession::IsRemoving(FGuid Guid) const
{
	return Pending.ContainsByPredicate(
	    [Guid](const FUpdateRequest& Next)
	    { return Next.Operation == EModUpdateOperation::Unsubscribe && Next.Target.Guid == Guid; });
}

FGuid FUpdateSession::Enqueue(FUpdateRequest Request)
{
	if (!IsCurrent() || !IsEnabled(Request, Distribution::GetSettings()) ||
	    (Request.Operation != EModUpdateOperation::SyncSubscriptions && !Request.Target.Guid.IsValid()))
	{
		return {};
	}
	Request.Target.Provider = Account.Provider;
	const auto MatchesRequest = [&Request](const FUpdateRequest& Other)
	{
		const bool bSamePolicy = Request.Operation == EModUpdateOperation::SyncSubscriptions ||
		                         Request.Operation == EModUpdateOperation::CheckForUpdates ||
		                         Other.bAutomatic == Request.bAutomatic;
		return SameIntent(Request, Other) && bSamePolicy && Other.bRestore == Request.bRestore;
	};
	// Opposite writes are ordered, including subscribe/unsubscribe/subscribe.
	if (!IsMutation(Request.Operation))
	{
		if (Active.IsSet() && MatchesRequest(*Active))
		{
			return Active->Id;
		}
		if (const FUpdateRequest* Existing = Pending.FindByPredicate(MatchesRequest))
		{
			return Existing->Id;
		}
	}
	if (Pending.Num() >= MaxPending)
	{
		return {};
	}

	Failures.RemoveAll([&Request](const FUpdateFailure& Failure) { return ReplacesFailure(Request, Failure); });
	Request.Id = FGuid::NewGuid();
	const FGuid Id = Request.Id;
	const bool bCancelInstall = Request.Operation == EModUpdateOperation::Unsubscribe && Active.IsSet() &&
	                            Active->Operation == EModUpdateOperation::InstallSubscription &&
	                            Active->Target.Guid == Request.Target.Guid;
	Pending.Add(MoveTemp(Request));
	if (bCancelInstall)
	{
		StopActive(UpdateError(TEXT("Superseded"), TEXT("The player requested removal of this subscription.")));
	}
	return Id;
}

TArray<FGuid> FUpdateSession::QueueInstalled(EModUpdateOperation Operation, const TArray<FGuid>& ModGuids,
                                             bool bAutomatic)
{
	TArray<FGuid> Ids;
	const TMap<FGuid, FString> Pins = GetPinnedVersions();
	for (const auto& Pair : Inventory->Installed)
	{
		const FModInstallation& Local = Pair.Value;
		if (Local.Provider != Account.Provider || !Local.bManaged || Pins.Contains(Local.Guid) ||
		    (!ModGuids.IsEmpty() && !ModGuids.Contains(Local.Guid)))
		{
			continue;
		}
		FUpdateRequest Request;
		Request.Operation = Operation;
		Request.Target.Guid = Local.Guid;
		Request.Target.ItemId = Local.ItemId;
		Request.bAutomatic = bAutomatic;
		const FGuid Id = Enqueue(MoveTemp(Request));
		if (Id.IsValid())
		{
			Ids.Add(Id);
		}
	}
	return Ids;
}

TArray<FGuid> FUpdateSession::Retry(double Now)
{
	// Enqueue consumes a matching failure only when it accepts the work.
	TArray<FUpdateRequest> Due;
	for (const FUpdateFailure& Failure : Failures)
	{
		if (Now == 0.0 || (Failure.RetryAt > 0.0 && Now >= Failure.RetryAt))
		{
			FUpdateRequest& Copy = Due.Add_GetRef(Failure.Request);
			Copy.Attempts = Now == 0.0 ? 0 : Copy.Attempts + 1;
		}
	}

	TArray<FGuid> Ids;
	for (FUpdateRequest& Request : Due)
	{
		const FGuid Id = Enqueue(MoveTemp(Request));
		if (Id.IsValid())
		{
			Ids.Add(Id);
		}
	}
	return Ids;
}

void FUpdateSession::Tick(double Now, const FModDistributionSettings& Settings)
{
	if (Active.IsSet())
	{
		if (!IsEnabled(*Active, Settings))
		{
			StopActive(UpdateError(TEXT("Disabled"), TEXT("This operation has been disabled.")));
		}
		else if (TransferFailure.IsSet())
		{
			Finish(UpdateError(TEXT("AcquisitionFailed"), MoveTemp(TransferFailure.GetValue())));
		}
		else if (TransferId.IsValid())
		{
			// A player can remove a package or change the profile while the
			// download is queued. Respect either choice until commit starts.
			const FModInstallation* Local = Inventory->Installed.Find(RequestedRelease.Guid);
			const FString Pin = GetPinnedVersions().FindRef(RequestedRelease.Guid);
			if (Active->Operation == EModUpdateOperation::Update &&
			    (!Local || Local->Provider != Account.Provider || !Local->bManaged))
			{
				StopActive(UpdateError(TEXT("Superseded"), TEXT("The original installation has been removed.")));
			}
			else if (!Pin.IsEmpty() && Pin != RequestedRelease.Version)
			{
				StopActive(UpdateError(TEXT("VersionPinned"), TEXT("The profile now requires a different release.")));
			}
		}
		else if (bMorePages)
		{
			FetchPage();
		}
		else if (Now >= Deadline)
		{
			StopActive(UpdateError(TEXT("Timeout"), TEXT("The provider did not finish the request in time.")));
		}
		return;
	}

	const bool bCanPoll = Account.LoginMode != EModProviderLoginMode::Explicit || Account.bHasAccessToken;
	if (bCanPoll && Now >= NextSync && Settings.bEnableSubscriptions && Settings.bEnableSubscriptionSync &&
	    Account.LoginMode != EModProviderLoginMode::Anonymous)
	{
		const bool bSupported = Distribution::Supports(Account.Provider, EModProviderOperation::Subscriptions);
		NextSync = Now + (bSupported ? SubscriptionInterval : 30.0);
		if (bSupported)
		{
			FUpdateRequest Request;
			Request.Operation = EModUpdateOperation::SyncSubscriptions;
			Request.bAutomatic = true;
			Enqueue(MoveTemp(Request));
		}
	}
	if (bCanPoll && Now >= NextCheck && Settings.bEnableUpdateCheck)
	{
		// A provider module can register after GameInstance startup.
		const bool bReady = Distribution::Supports(Account.Provider, EModProviderOperation::Details) ||
		                    Distribution::Supports(Account.Provider, EModProviderOperation::Versions);
		NextCheck = Now + (bReady ? CheckInterval : 30.0);
		if (bReady)
		{
			const bool bAuto = Settings.bEnableAutoUpdate && Settings.bAutoInstallAfterDownload;
			QueueInstalled(bAuto ? EModUpdateOperation::Update : EModUpdateOperation::CheckForUpdates, {}, true);
		}
	}
	Retry(Now);
	if (!Pending.IsEmpty())
	{
		Active = MoveTemp(Pending[0]);
		Pending.RemoveAt(0, 1, EAllowShrinking::No);
		if (!IsEnabled(*Active, Settings))
		{
			Finish(UpdateError(TEXT("Disabled"), TEXT("This operation has been disabled.")));
			return;
		}
		Start();
	}
}

bool FUpdateSession::Cancel(FGuid Id)
{
	FModProviderResult Reason = UpdateError(TEXT("Cancelled"), TEXT("The update request was cancelled."));
	if (Active.IsSet() && Active->Id == Id)
	{
		return StopActive(MoveTemp(Reason));
	}
	const int32 Index = Pending.IndexOfByPredicate([Id](const FUpdateRequest& Request) { return Request.Id == Id; });
	if (Index == INDEX_NONE)
	{
		return false;
	}
	FUpdateRequest Request = MoveTemp(Pending[Index]);
	Pending.RemoveAt(Index);
	FModUpdateResult Outcome;
	Outcome.Result = MoveTemp(Reason);
	Publish(Request, MoveTemp(Outcome));
	return true;
}

void FUpdateSession::HandleTransferResult(FGuid Id, const FModProviderResult& Result)
{
	if (!bStopping && Id.IsValid() && Id == TransferId && IsCurrent())
	{
		if (Result.ErrorCode == TEXT("SessionChanged") || Result.ErrorCode == TEXT("PlayerRemoved"))
		{
			Retire();
			return;
		}
		Finish(Result);
	}
}

void FUpdateSession::FollowInstallation(const FModInstallation& Installed)
{
	if (!Installed.bManaged || !Installed.Guid.IsValid() || Account.Provider != Installed.Provider || !IsCurrent() ||
	    Subscriptions.Contains(Installed.Guid) ||
	    !Distribution::Supports(Installed.Provider, EModProviderOperation::Subscribe))
	{
		return;
	}
	if (IsRemoving(Installed.Guid))
	{
		return;
	}
	FUpdateRequest Request;
	Request.Operation = EModUpdateOperation::Subscribe;
	Request.Target.Guid = Installed.Guid;
	Request.Target.ItemId = Installed.ItemId;
	Request.bAutomatic = true;
	Enqueue(MoveTemp(Request));
}

bool FUpdateSession::StopActive(FModProviderResult Reason)
{
	if (bStopping)
	{
		return false;
	}
	{
		TGuardValue<bool> Guard(bStopping, true);
		if (TransferId.IsValid())
		{
			UModAcquisitionSubsystem* Queue = Acquisition();
			if (Queue && !Queue->CancelDownload(TransferId))
			{
				return false;
			}
		}
		if (CancelProvider)
		{
			TFunction<void()> StopProvider = MoveTemp(CancelProvider);
			StopProvider();
		}
	}
	Finish(MoveTemp(Reason));
	return true;
}

void FUpdateSession::Finish(FModProviderResult Result, FModInstallation Installation)
{
	FUpdateRequest Request = MoveTemp(*Active);
	Active.Reset();
	TransferId.Invalidate();
	TransferFailure.Reset();
	RequestedRelease = {};
	CancelProvider = nullptr;
	Page = 0;
	ExpectedTotal = 0;
	Collected.Reset();
	PageKeys.Reset();
	bMorePages = false;

	FModUpdateResult Outcome;
	Outcome.Result = MoveTemp(Result);
	Outcome.Installation = MoveTemp(Installation);
	Publish(Request, MoveTemp(Outcome));
}

void FUpdateSession::Publish(const FUpdateRequest& Request, FModUpdateResult Outcome)
{
	if (!IsCurrent())
	{
		return;
	}
	Outcome.RequestId = Request.Id;
	Outcome.ModGuid = Request.Target.Guid;
	Outcome.Operation = Request.Operation;
	Outcome.bAutomatic = Request.bAutomatic;
	Outcome.Provider = Account.Provider;

	// A later explicit mutation supersedes any retry of the earlier one.
	const bool bSubscription =
	    IsMutation(Request.Operation) || Request.Operation == EModUpdateOperation::InstallSubscription;
	const bool bSuperseded =
	    bSubscription &&
	    Pending.ContainsByPredicate([&Request](const FUpdateRequest& Next)
	                                { return IsMutation(Next.Operation) && Next.Target.Guid == Request.Target.Guid; });
	if (!Outcome.Result.bSuccess && !bSuperseded && Outcome.Result.ErrorCode != TEXT("Cancelled") &&
	    Outcome.Result.ErrorCode != TEXT("Superseded"))
	{
		if (Failures.Num() >= MaxFailures)
		{
			Failures.RemoveAt(0);
		}
		Failures.Add({Request, Outcome, RetryTime(Request, Outcome.Result)});
	}
	// Broadcast last. The listener can cancel, retry or destroy this instance.
	Owner->OnUpdateFinished.Broadcast(Player.Get(), Outcome);
}
} // namespace Mod::Management
