// Copyright (c) 2026 Nelaric Contributors
/** @file ModUpdateDiscovery.cpp
 * @brief Retrieves provider pages, reconciles subscriptions and selects ModManagement releases.
 * @details Only a complete response can replace a snapshot or cause an acquisition.
 */
#include "Updates/ModUpdateSession.h"

#include "Engine/LocalPlayer.h"
#include "HAL/PlatformTime.h"
#include "ModAcquisitionSubsystem.h"
#include "ModPackageExtensions.h"
#include "ModProfiles.h"

namespace Mod::Management
{
namespace
{
constexpr int32 PageSize = 50;
constexpr int32 MaxRecords = 10000;
constexpr int32 MaxPages = 500;
constexpr double PageTimeout = 90.0;

FModProviderResult UpdateSuccess()
{
	FModProviderResult Result;
	Result.bSuccess = true;
	return Result;
}

FModProviderResult UpdateSuperseded()
{
	return UpdateError(TEXT("Superseded"), TEXT("The installation or subscription has changed."));
}

bool MatchesUpdateSource(const FModListing& Target, const FModInstallation* Local)
{
	return Local && Local->bManaged && Local->Guid == Target.Guid && Local->Provider == Target.Provider &&
	       (Target.ItemId.IsEmpty() || Target.ItemId.Equals(Local->ItemId, ESearchCase::CaseSensitive));
}

bool MatchesUpdateItem(const FModListing& Target, const FModListing& Item)
{
	return Target.Guid == Item.Guid && Target.Provider == Item.Provider &&
	       (Target.ItemId.IsEmpty() || Target.ItemId.Equals(Item.ItemId, ESearchCase::CaseSensitive));
}

FModListing UpdateLocator(const FModListing& Item)
{
	FModListing Listing;
	Listing.Guid = Item.Guid;
	Listing.Provider = Item.Provider;
	Listing.ItemId = Item.ItemId;
	return Listing;
}
} // namespace

void FUpdateSession::Start()
{
	const FModListing& Target = Active->Target;
	const FModInstallation* Local = Inventory->Installed.Find(Target.Guid);
	switch (Active->Operation)
	{
	case EModUpdateOperation::InstallAndSubscribe:
		if (!Distribution::Supports(Account.Provider, EModProviderOperation::Subscribe))
		{
			Finish(UpdateError(TEXT("Unsupported"), TEXT("This provider cannot accept subscriptions.")));
			return;
		}
		Install(Target);
		return;
	case EModUpdateOperation::Subscribe:
		if (Active->bAutomatic && (IsRemoving(Target.Guid) || !MatchesUpdateSource(Target, Local)))
		{
			Finish(UpdateSuperseded());
			return;
		}
		if (Active->bAutomatic && Subscriptions.Contains(Target.Guid))
		{
			Finish(UpdateSuccess());
			return;
		}
		ReadOperation = EModProviderOperation::Subscribe;
		break;
	case EModUpdateOperation::Unsubscribe:
		ReadOperation = EModProviderOperation::Unsubscribe;
		break;
	case EModUpdateOperation::SyncSubscriptions:
		ReadOperation = EModProviderOperation::Subscriptions;
		break;
	case EModUpdateOperation::InstallSubscription:
	{
		const FModListing* Followed = Subscriptions.Find(Target.Guid);
		if (!Followed || !MatchesUpdateItem(Target, *Followed) || Local || IsRemoving(Target.Guid) ||
		    (!Active->bRestore && Inventory->HasSeen(Target.Guid, {})))
		{
			Finish(UpdateSuperseded());
			return;
		}
		Install(*Followed);
		return;
	}
	case EModUpdateOperation::VersionHistory:
		ReadOperation = EModProviderOperation::Versions;
		break;
	case EModUpdateOperation::CheckForUpdates:
	case EModUpdateOperation::Update:
		if (!MatchesUpdateSource(Target, Local))
		{
			Finish(UpdateSuperseded());
			return;
		}
		if (GetPinnedVersions().Contains(Target.Guid))
		{
			Finish(UpdateError(TEXT("VersionPinned"), TEXT("The active profile locks this mod's release.")));
			return;
		}
		ReadOperation = Distribution::Supports(Account.Provider, EModProviderOperation::Details)
		                    ? EModProviderOperation::Details
		                    : EModProviderOperation::Versions;
		break;
	}
	FetchPage();
}

void FUpdateSession::FetchPage()
{
	FModProviderRequest Request;
	Request.Operation = ReadOperation;
	Request.Listing = UpdateLocator(Active->Target);
	Request.Page = Page;
	Request.PageSize = PageSize;
	bMorePages = false;
	Deadline = FPlatformTime::Seconds() + PageTimeout;

	const FGuid Id = Active->Id;
	const int32 RequestedPage = Page;
	TWeakPtr<FUpdateSession> Weak = AsShared();
	auto Complete = [Weak, Id, RequestedPage](FModProviderResult Response)
	{
		const TSharedPtr<FUpdateSession> Session = Weak.Pin();
		if (Session && !Session->bStopping && Session->Active.IsSet() && Session->Active->Id == Id &&
		    Session->Page == RequestedPage && Session->IsCurrent())
		{
			Session->CancelProvider = nullptr;
			Session->Receive(MoveTemp(Response));
		}
	};
	auto StopProvider = Distribution::Execute(Player.Get(), Account.Provider, Request, {}, MoveTemp(Complete));
	// Execute may complete inline, start a download, or cause game teardown.
	if (Active.IsSet() && Active->Id == Id && Page == RequestedPage && !TransferId.IsValid() && !bRetired)
	{
		CancelProvider = MoveTemp(StopProvider);
	}
	else if (bRetired && StopProvider)
	{
		StopProvider();
	}
}

void FUpdateSession::Receive(FModProviderResult Response)
{
	if (!Response.bSuccess)
	{
		if (Response.ErrorCode == TEXT("SessionChanged") || Response.ErrorCode == TEXT("PlayerRemoved"))
		{
			Retire();
			return;
		}
		Response.Items.Reset();
		Finish(MoveTemp(Response));
		return;
	}
	if (!IsEnabled(*Active, Distribution::GetSettings()))
	{
		Finish(UpdateError(TEXT("Disabled"), TEXT("The game disabled this operation during the request.")));
		return;
	}
	if ((ReadOperation == EModProviderOperation::Subscriptions || ReadOperation == EModProviderOperation::Versions) &&
	    !CollectPage(Response))
	{
		return;
	}

	switch (Active->Operation)
	{
	case EModUpdateOperation::Subscribe:
	case EModUpdateOperation::Unsubscribe:
	case EModUpdateOperation::SyncSubscriptions:
		ApplySubscriptions(MoveTemp(Response));
		break;
	case EModUpdateOperation::CheckForUpdates:
	case EModUpdateOperation::Update:
		ApplyReleases(MoveTemp(Response));
		break;
	default:
		Finish(MoveTemp(Response));
		break;
	}
}

bool FUpdateSession::CollectPage(FModProviderResult& Response)
{
	const int32 Count = Response.Items.Num();
	ExpectedTotal = FMath::Max(ExpectedTotal, Response.Total);
	if (ExpectedTotal > MaxRecords || Count > MaxRecords - Collected.Num())
	{
		Finish(UpdateError(TEXT("TooManyResults"), TEXT("The provider response exceeds the page limit.")));
		return false;
	}

	const bool bVersions = ReadOperation == EModProviderOperation::Versions;
	for (FModListing& Item : Response.Items)
	{
		if (!Item.Guid.IsValid() || Item.Provider != Account.Provider ||
		    (bVersions && (!MatchesUpdateItem(Active->Target, Item) || Item.Version.IsEmpty())))
		{
			Finish(UpdateError(TEXT("InvalidListing"), TEXT("A provider record has no matching mod identity.")));
			return false;
		}
		// A changing page order or a provider ignoring pagination must
		// never turn a partial read into an authoritative subscription list.
		const FString Key = bVersions ? Item.Version : Item.Guid.ToString(EGuidFormats::Digits);
		if (PageKeys.Contains(Key))
		{
			Finish(UpdateError(TEXT("InconsistentPage"), TEXT("The provider repeated a record across pages.")));
			return false;
		}
		PageKeys.Add(Key);
		Collected.Add(MoveTemp(Item));
	}

	if (ExpectedTotal > 0 && Collected.Num() > ExpectedTotal)
	{
		Finish(UpdateError(TEXT("InconsistentPage"), TEXT("The number of results changed during the request.")));
		return false;
	}
	const bool bContinue = ExpectedTotal > 0 ? Collected.Num() < ExpectedTotal : Count == PageSize;
	if (bContinue)
	{
		if (Count == 0 || Page + 1 >= MaxPages)
		{
			Finish(UpdateError(TEXT("IncompletePage"), TEXT("The provider did not return a complete list.")));
			return false;
		}
		++Page;
		bMorePages = true;
		return false;
	}

	Response.Items = MoveTemp(Collected);
	Response.Total = Response.Items.Num();
	return true;
}

void FUpdateSession::ApplySubscriptions(FModProviderResult Response)
{
	const FModListing& Target = Active->Target;
	if (Active->Operation == EModUpdateOperation::Unsubscribe)
	{
		Subscriptions.Remove(Target.Guid);
		Response.Items.Reset();
		Response.Total = 0;
		Finish(MoveTemp(Response));
		return;
	}

	const bool bSync = Active->Operation == EModUpdateOperation::SyncSubscriptions;
	if (bSync)
	{
		Subscriptions.Reset();
	}
	else
	{
		// Mutation endpoints may acknowledge a write without returning a
		// listing. Keep the caller's locator and resolve it in acquisition.
		if (Response.Items.IsEmpty())
		{
			Response.Items.Add(UpdateLocator(Target));
		}
		else if (Response.Items.Num() != 1 || !MatchesUpdateItem(Target, Response.Items[0]))
		{
			Finish(UpdateError(TEXT("InvalidListing"), TEXT("The provider acknowledged a different subscription.")));
			return;
		}
		Response.Total = 1;
	}

	for (const FModListing& Item : Response.Items)
	{
		Subscriptions.Add(Item.Guid, Item);
		const bool bRestore = !bSync && Active->bRestore;
		if (Inventory->Installed.Contains(Item.Guid) || (!bRestore && Inventory->HasSeen(Item.Guid, {})))
		{
			continue;
		}
		// An unsubscribe queued during this read takes precedence over
		// the stale page, even if the platform is eventually consistent.
		if (!IsRemoving(Item.Guid))
		{
			FUpdateRequest Request;
			Request.Operation = EModUpdateOperation::InstallSubscription;
			Request.Target = UpdateLocator(Item);
			Request.bAutomatic = true;
			Request.bRestore = bRestore;
			Enqueue(MoveTemp(Request));
		}
	}
	if (bSync)
	{
		Failures.RemoveAll(
		    [this](const FUpdateFailure& Failure)
		    {
			    return Failure.Request.Operation == EModUpdateOperation::InstallSubscription &&
			           !Subscriptions.Contains(Failure.Request.Target.Guid);
		    });
	}
	Finish(MoveTemp(Response));
}

void FUpdateSession::ApplyReleases(FModProviderResult Response)
{
	const FModListing& Target = Active->Target;
	const FModInstallation* Local = Inventory->Installed.Find(Target.Guid);
	// Both inventory and profile can change while a provider read is pending.
	if (!MatchesUpdateSource(Target, Local) || GetPinnedVersions().Contains(Target.Guid))
	{
		Updates.Remove(Target.Guid);
		Finish(UpdateSuperseded());
		return;
	}

	if (ReadOperation == EModProviderOperation::Details && Response.Items.IsEmpty())
	{
		Finish(UpdateError(TEXT("NotFound"), TEXT("The installed mod is unavailable from its original source.")));
		return;
	}
	const FModListing* Newest = nullptr;
	for (const FModListing& Item : Response.Items)
	{
		if (!MatchesUpdateItem(Target, Item) || !Loader::FVersionRange().Contains(Item.Version))
		{
			Finish(UpdateError(TEXT("InvalidListing"), TEXT("The provider returned an incompatible release.")));
			return;
		}
		if (IsNewerRelease(Item.Version, Newest ? Newest->Version : Local->Version))
		{
			Newest = &Item;
		}
	}
	if (!Newest)
	{
		Updates.Remove(Target.Guid);
		Finish(UpdateSuccess());
		return;
	}

	Updates.Add(Target.Guid, *Newest);
	if (Active->Operation == EModUpdateOperation::CheckForUpdates ||
	    (Active->bAutomatic && Inventory->HasSeen(Target.Guid, Newest->Version)))
	{
		FModProviderResult Available = UpdateSuccess();
		Available.Items.Add(*Newest);
		Available.Total = 1;
		Finish(MoveTemp(Available));
		return;
	}
	Install(*Newest);
}

void FUpdateSession::Install(const FModListing& Release)
{
	if (!IsCurrent() || !IsEnabled(*Active, Distribution::GetSettings()))
	{
		Finish(UpdateError(TEXT("Disabled"), TEXT("This installation is no longer enabled.")));
		return;
	}

	RequestedRelease = Release;
	const FString Pin = GetPinnedVersions().FindRef(Release.Guid);
	if (!Pin.IsEmpty())
	{
		if (Active->Operation == EModUpdateOperation::Update ||
		    (Active->Operation == EModUpdateOperation::InstallAndSubscribe && !Release.Version.IsEmpty() &&
		     Release.Version != Pin))
		{
			Finish(UpdateError(TEXT("VersionPinned"), TEXT("The current profile protects this version.")));
			return;
		}
		// A subscription may supply an older missing lock. Never reuse a
		// latest-release URL or changelog to resolve a different version.
		if (Pin != Release.Version)
		{
			RequestedRelease = UpdateLocator(Release);
			RequestedRelease.Version = Pin;
		}
	}

#if PLATFORM_ANDROID || PLATFORM_IOS
	if (RequestedRelease.bNative)
	{
		Finish(UpdateError(TEXT("UnsupportedPlatform"), TEXT("Mobile installations require content-only packages.")));
		return;
	}
#endif

	UModAcquisitionSubsystem* Queue = Acquisition();
	if (!Queue || Inventory->Acquiring.Contains(Release.Guid))
	{
		Finish(UpdateError(TEXT("ServiceUnavailable"), TEXT("Another download is pending or the queue is busy.")));
		return;
	}

	FModListing Source = UpdateLocator(RequestedRelease);
	Source.Version = RequestedRelease.Version;
	// Only catalog responses can provide a release URL. The manual entry
	// point accepts a locator and strips caller-supplied URLs.
	Source.DownloadUrl = RequestedRelease.DownloadUrl;
	const FGuid Id = Active->Id;
	Inventory->Acquiring.Add(Source.Guid);
	TWeakPtr<FUpdateSession> Weak = AsShared();
	auto Complete = [Weak, History = Inventory, Id, Guid = Source.Guid](bool bSuccess, FModInstallation Local,
	                                                                  FString Error)
	{
		History->Acquiring.Remove(Guid);
		const TSharedPtr<FUpdateSession> Session = Weak.Pin();
		if (Session && !Session->bStopping && Session->Active.IsSet() && Session->Active->Id == Id && Session->IsCurrent())
		{
			Session->InstalledMod(bSuccess, MoveTemp(Local), MoveTemp(Error));
		}
	};
	const FGuid Handle = Queue->Acquire(Player.Get(), Source, MoveTemp(Complete));
	if (Active.IsSet() && Active->Id == Id && !bRetired)
	{
		TransferId = Handle;
		if (!Handle.IsValid())
		{
			Inventory->Acquiring.Remove(Source.Guid);
			Finish(UpdateError(TEXT("AcquisitionFailed"), TEXT("The acquisition queue rejected this mod.")));
		}
	}
	else if (bRetired && Handle.IsValid())
	{
		Queue->CancelDownload(Handle);
	}
}

void FUpdateSession::InstalledMod(bool bSuccess, FModInstallation Installed, FString Error)
{
	if (!bSuccess)
	{
		// Acquire reports only text. The matching queue event supplies the
		// provider code and action URL later in the same game-thread turn.
		// Keep a fallback for synchronous rejection and shutdown.
		TransferFailure = MoveTemp(Error);
		return;
	}
	if (!MatchesUpdateSource(RequestedRelease, &Installed) ||
	    (!RequestedRelease.Version.IsEmpty() && RequestedRelease.Version != Installed.Version))
	{
		Finish(UpdateError(TEXT("SourceMismatch"), TEXT("The installation differs from the requested release.")));
		return;
	}
	if (Active->Operation == EModUpdateOperation::InstallAndSubscribe)
	{
		FollowInstallation(Installed);
	}
	Updates.Remove(Installed.Guid);
	RequestedRelease.Version = Installed.Version;
	RequestedRelease.ItemId = Installed.ItemId;
	FModProviderResult Result = UpdateSuccess();
	Result.Items.Add(MoveTemp(RequestedRelease));
	Result.Total = 1;
	Finish(MoveTemp(Result), MoveTemp(Installed));
}
} // namespace Mod::Management
