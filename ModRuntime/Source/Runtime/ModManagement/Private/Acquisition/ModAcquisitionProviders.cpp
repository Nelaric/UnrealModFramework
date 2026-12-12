// Copyright (c) 2026 Nelaric Contributors
/** @file ModAcquisitionProviders.cpp
 * @brief Source selection, platform transfers and authorization hand-off.
 */
#include "ModTransferQueue.h"
#include "Async/Async.h"
#include "Engine/LocalPlayer.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "ModDistributionSettings.h"
#include "ModProviderSession.h"
#include "Misc/Paths.h"
#include "ModFileSource.h"

namespace Mod::Management
{
namespace
{
bool MatchesNeed(const FModListing& Item, const FNeed& Need)
{
	if (Need.Listing.Guid.IsValid() && Item.Guid != Need.Listing.Guid)
	{
		return false;
	}
	return (Need.Listing.Version.IsEmpty() || Need.Listing.Version == Item.Version) &&
	       (Item.Version.IsEmpty() ? Need.Versions.Minimum.IsEmpty() && Need.Versions.Before.IsEmpty()
	                               : Need.Versions.Contains(Item.Version));
}

void Prefer(TArray<FName>& Providers, FName Provider)
{
	if (!Provider.IsNone() && Providers.Remove(Provider))
	{
		Providers.Insert(Provider, 0);
	}
}

bool NeedsUserAction(FName Code)
{
	return Code == TEXT("LoginRequired") || Code == TEXT("UserActionRequired") ||
	       Code == TEXT("AuthenticationRequired") || Code == TEXT("AuthorizationRequired");
}
} // namespace

void FTransferQueue::Pump()
{
	if (Active || bClosed)
	{
		return;
	}
	for (const FJob& Job : Jobs)
	{
		if (!Job->bPaused && (!Active || Job->Priority > Active->Priority))
		{
			Active = Job;
		}
	}
	if (!Active)
	{
		return;
	}
	if (!Distribution::GetSettings().bEnablePlatformDownloads)
	{
		Reject(TEXT("Disabled"), TEXT("Platform downloads are disabled."));
		return;
	}
	if (Active->bFetching)
	{
		Fetch();
		return;
	}
	if (!Active->Destination.IsEmpty())
	{
		Active->Selected = Active->Current.Listing;
		Inspect({});
		return;
	}
	ResolveNext();
}

void FTransferQueue::ResolveNext()
{
	FTransfer& Job = *Active;
	FModListing& Target = Job.Current.Listing;
	if (!Target.Guid.IsValid() &&
	    (Target.Provider.IsNone() || (Target.ItemId.IsEmpty() && Target.DownloadUrl.IsEmpty())))
	{
		Reject(TEXT("InvalidRequest"), TEXT("Specify a Mod GUID or a concrete provider item."));
		return;
	}
	if (const FString* Pin = Job.Pins.Find(Target.Guid))
	{
		if ((!Target.Version.IsEmpty() && Target.Version != *Pin) || !Job.Current.Versions.Contains(*Pin))
		{
			Reject(TEXT("VersionLocked"), TEXT("A requested release conflicts with the profile version lock."));
			return;
		}
		Target.Version = *Pin;
	}
	Job.LastFailure = {};
	Job.Providers = Distribution::GetEnabledProviders();
	const auto Settings = Distribution::GetSettings();
	Prefer(Job.Providers, Settings.DefaultProvider);
	for (const auto& Local : GetInstallations())
	{
		if (Target.Guid.IsValid() && Local.Guid == Target.Guid)
		{
			Prefer(Job.Providers, Local.Provider);
			if (!Job.Ready.IsEmpty() && (Target.Version.IsEmpty() || Local.Version == Target.Version) &&
			    Job.Current.Versions.Contains(Local.Version))
			{
				Job.Selected = Target;
				Inspect(Local);
				return;
			}
		}
	}
	if (!Job.Ready.IsEmpty() && !Settings.bAutoDownloadDependencies)
	{
		Reject(TEXT("MissingDependency"), TEXT("A required Mod is missing and automatic downloads are disabled."));
		return;
	}
	if (!Target.Provider.IsNone())
	{
		// An explicitly selected item, URL or account must not be forwarded to a different provider.
		Job.Providers = {Target.Provider};
	}
	Job.Providers.RemoveAll(
	    [&Job](FName Provider)
	    {
		    return (!Job.AllowedProviders.IsEmpty() && !Job.AllowedProviders.Contains(Provider)) ||
		           !Distribution::Supports(Provider, EModProviderOperation::Download);
	    });
	Job.Candidates.Reset();
	FindSource();
}

void FTransferQueue::FindSource()
{
	FTransfer& Job = *Active;
	while (!Job.Providers.IsEmpty())
	{
		const FName Provider = Job.Providers[0];
		Job.Providers.RemoveAt(0);
		FModProviderRequest Query;
		Query.Listing = Job.Current.Listing;
		Query.Listing.Provider = Provider;
		if (!Query.Listing.ItemId.IsEmpty() || !Query.Listing.DownloadUrl.IsEmpty())
		{
			Job.Candidates.Add(Query.Listing);
			Fetch();
			return;
		}
		const bool bRange = !Job.Current.Versions.Before.IsEmpty() || !Query.Listing.Version.IsEmpty();
		if (bRange && Distribution::Supports(Provider, EModProviderOperation::Versions))
		{
			Query.Operation = EModProviderOperation::Versions;
		}
		else if (Distribution::Supports(Provider, EModProviderOperation::Details))
		{
			Query.Operation = EModProviderOperation::Details;
		}
		else if (Distribution::Supports(Provider, EModProviderOperation::Search))
		{
			Query.Operation = EModProviderOperation::Search;
			Query.Query = Query.Listing.Guid.ToString(EGuidFormats::Digits).ToLower();
		}
		else
		{
			Job.Candidates.Add(Query.Listing);
			Fetch();
			return;
		}
		Query.PageSize = 100;
		Request(Provider, MoveTemp(Query),
		        [this, Provider](FModProviderResult Result)
		        {
			        if (Result.bSuccess)
			        {
				        for (FModListing& Item : Result.Items)
				        {
					        if (MatchesNeed(Item, Active->Current))
					        {
						        Item.Provider = Provider;
						        Active->Candidates.Add(MoveTemp(Item));
					        }
				        }
			        }
			        else
			        {
				        Active->LastFailure = MoveTemp(Result);
			        }
			        if (Active->Candidates.IsEmpty())
			        {
				        FindSource();
				        return;
			        }
			        // Pop the highest compatible release first, comparing the three decimal components.
			        Active->Candidates.StableSort(
			            [](const FModListing& Left, const FModListing& Right)
			            {
				            if (Left.Version.IsEmpty() || Right.Version.IsEmpty())
				            {
					            return Left.Version.IsEmpty() && !Right.Version.IsEmpty();
				            }
				            return Loader::FVersionRange{FString(), Right.Version}.Contains(Left.Version);
			            });
			        Fetch();
		        });
		return;
	}
	if (!Job.LastFailure.Error.IsEmpty())
	{
		Finish(Active, MoveTemp(Job.LastFailure));
	}
	else
	{
		Reject(TEXT("NotFound"), TEXT("No enabled provider has a matching Mod release."));
	}
}

void FTransferQueue::Request(FName Source, FModProviderRequest Query, TFunction<void(FModProviderResult)> OnResult)
{
	const auto Job = Active;
	if (!Job->bServer && !Job->Player.IsValid())
	{
		Reject(TEXT("PlayerRemoved"), TEXT("The player for this operation is no longer present."));
		return;
	}
	FModProviderSession Session;
	if (Distribution::GetSession(Job->Player.Get(), Source, Session))
	{
		const auto* Expected = Job->Accounts.Find(Source);
		if (Expected && *Expected != Session.AccountId)
		{
			Reject(TEXT("SessionChanged"), TEXT("The account that requested the download has changed."));
			return;
		}
		if (!Session.AccountId.IsEmpty())
		{
			Job->Accounts.Add(Source, Session.AccountId);
		}
	}
	const uint64 Epoch = ++Job->Generation;
	const auto Weak = TWeakPtr<FTransferQueue>(AsShared());
	const auto WeakJob = TWeakPtr<FTransfer>(Job);
	auto Progress = [Weak, WeakJob, Epoch, Start = FPlatformTime::Seconds()](int64 Received, int64 Total)
	{
		const auto Self = Weak.Pin();
		const auto Current = WeakJob.Pin();
		if (Self && Current && Self->Active == Current && Current->Generation == Epoch && Self->Owner.IsValid())
		{
			const double Elapsed = FMath::Max(0.001, FPlatformTime::Seconds() - Start);
			Self->Owner->OnDownloadProgress.Broadcast(Current->Id, Current->Current.Listing.Guid, Received, Total,
			                                          static_cast<float>(Received / Elapsed));
		}
	};
	auto Complete = [Weak, WeakJob, Source, Epoch, OnResult = MoveTemp(OnResult)](FModProviderResult Result) mutable
	{
		// A provider may finish inline, cancel synchronously or outlive the player that started it.
		AsyncTask(ENamedThreads::GameThread,
		          [Weak, WeakJob, Source, Epoch, Result = MoveTemp(Result), OnResult = MoveTemp(OnResult)]() mutable
		          {
			          const auto Self = Weak.Pin();
			          const auto Current = WeakJob.Pin();
			          if (!Self || !Current || Self->Active != Current || Current->Generation != Epoch)
			          {
				          return;
			          }
			          Current->Cancel = {};
			          if (Result.ErrorCode == TEXT("SessionChanged") || Result.ErrorCode == TEXT("Cancelled"))
			          {
				          Self->Finish(Current, MoveTemp(Result));
				          return;
			          }
			          if (!Result.bSuccess && NeedsUserAction(Result.ErrorCode) && Self->Owner.IsValid() &&
			              Self->Owner->OnDownloadActionRequired.IsBound())
			          {
				          Current->bPaused = true;
				          Self->Active.Reset();
				          Self->Owner->OnDownloadActionRequired.Broadcast(Current->Id, Source, Result);
				          Self->Schedule();
				          return;
			          }
			          OnResult(MoveTemp(Result));
		          });
	};
	auto Stop = Distribution::Execute(Job->Player.Get(), Source, Query, MoveTemp(Progress), MoveTemp(Complete));
	if (Active == Job && Job->Generation == Epoch)
	{
		Job->Cancel = MoveTemp(Stop);
	}
	else if (Stop)
	{
		Stop();
	}
}

void FTransferQueue::Fetch()
{
	FTransfer& Job = *Active;
	if (!Job.bFetching)
	{
		const FString Root = IO::ModStorageDirectory();
		const FString Directory = Root / TEXT("Downloads");
		if (Root.IsEmpty() || !IFileManager::Get().MakeDirectory(*Directory, true))
		{
			Reject(TEXT("StorageUnavailable"), TEXT("Could not create the download directory."));
			return;
		}
		Job.Destination = Directory / (FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".mod"));
		Job.Selected = Job.Candidates.Pop(EAllowShrinking::No);
		Job.bFetching = true;
		Job.Retries = 0;
	}
	FModProviderRequest Query;
	Query.Operation = EModProviderOperation::Download;
	Query.Listing = Job.Selected;
	Query.FilePath = Job.Destination;
	Request(Job.Selected.Provider, MoveTemp(Query),
	        [this](FModProviderResult Result)
	        {
		        if (!Result.bSuccess &&
		            (Result.ErrorCode == TEXT("NetworkError") || Result.ErrorCode == TEXT("Timeout")) &&
		            Active->Retries++ < 2)
		        {
			        Fetch();
			        return;
		        }
		        Active->bFetching = false;
		        if (!Result.bSuccess)
		        {
			        IFileManager::Get().Delete(*Active->Destination, false, false, true);
			        Active->Destination.Reset();
			        Active->LastFailure = MoveTemp(Result);
			        if (!Active->Candidates.IsEmpty())
			        {
				        Fetch();
			        }
			        else
			        {
				        FindSource();
			        }
			        return;
		        }
		        // Never open a path supplied by a remote catalog or a provider callback.
		        Inspect({});
	        });
}
} // namespace Mod::Management
