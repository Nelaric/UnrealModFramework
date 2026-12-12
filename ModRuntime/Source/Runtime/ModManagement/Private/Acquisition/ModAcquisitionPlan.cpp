// Copyright (c) 2026 Nelaric Contributors
/** @file ModAcquisitionPlan.cpp
 * @brief Builds a dependency plan from actual package manifests before
 * committing any files.
 */
#include "ModTransferQueue.h"
#include "Async/Async.h"
#include "HAL/FileManager.h"
#include "ModArchiveInspection.h"
#include "ModProfiles.h"

namespace Mod::Management
{
void FTransferQueue::Inspect(const FModInstallation& Existing)
{
	const auto Job = Active;
	Job->bInspecting = true;
	const FString Path = Existing.Path.IsEmpty() ? Job->Destination : Existing.Path;
	const auto Weak = TWeakPtr<FTransferQueue>(AsShared());
	// Keep the staging file alive for a worker that was cancelled during a read.
	Async(EAsyncExecution::ThreadPool,
	      [Weak, Job, Path, Existing]()
	      {
		      auto Result = Loader::InspectArchive(Path);
		      AsyncTask(ENamedThreads::GameThread,
		                [Weak, Job, Existing, Result = MoveTemp(Result)]() mutable
		                {
			                if (const auto Self = Weak.Pin(); Self && Self->Active == Job)
			                {
				                Job->bInspecting = false;
				                Self->Accept(MoveTemp(Result), Existing);
			                }
		                });
	      });
}

bool FTransferQueue::AddRequirements(const Loader::FMountedPackage& Package, FString& Error)
{
	const auto Add = [this, &Error](const FString& Key, const Loader::FVersionRange& Range)
	{
		FGuid Id;
		if (!FGuid::Parse(Key, Id) || !Id.IsValid())
		{
			Error = TEXT("A required package has no valid GUID.");
			return false;
		}
		for (const FReadyArchive& Entry : Active->Ready)
		{
			if (Entry.Package.Guid == Id)
			{
				if (!Range.Contains(Entry.Package.Version))
				{
					Error = TEXT("Conflicting release requirements for ") + Key;
					return false;
				}
				return true;
			}
		}
		auto* Need = Active->Pending.FindByPredicate([Id](const FNeed& Value) { return Value.Listing.Guid == Id; });
		if (!Need)
		{
			if (Active->Pending.Num() + Active->Ready.Num() >= 256)
			{
				Error = TEXT("Too many packages in a single dependency plan.");
				return false;
			}
			Need = &Active->Pending.AddDefaulted_GetRef();
			Need->Listing.Guid = Id;
		}
		// Intersect requests for the same package, preserving the exclusive upper bound.
		auto& Bounds = Need->Versions;
		if (!Range.Minimum.IsEmpty() &&
		    (Bounds.Minimum.IsEmpty() || Loader::FVersionRange{Bounds.Minimum, {}}.Contains(Range.Minimum)))
		{
			Bounds.Minimum = Range.Minimum;
		}
		if (!Range.Before.IsEmpty() &&
		    (Bounds.Before.IsEmpty() || Loader::FVersionRange{{}, Bounds.Before}.Contains(Range.Before)))
		{
			Bounds.Before = Range.Before;
		}
		if (!Bounds.Minimum.IsEmpty() && !Bounds.Contains(Bounds.Minimum))
		{
			Error = TEXT("Empty version intersection for ") + Key;
			return false;
		}
		return true;
	};
	for (const auto& Dependency : Package.Extensions.Mods)
	{
		if (Dependency.bRequired && !Add(Dependency.ModId, Dependency.Versions))
		{
			return false;
		}
	}
	for (const auto& Service : Package.Extensions.Services)
	{
		// The version on a service declaration describes the service, not its supplying package.
		if (Service.bRequired && !Add(Service.Provider, {}))
		{
			return false;
		}
	}
	return true;
}

void FTransferQueue::Accept(Loader::FLoadResult Result, const FModInstallation& Existing)
{
	auto& Job = *Active;
	auto& Package = Result.Package;
	const bool bDownloaded = Existing.Path.IsEmpty();
	if (!Result.IsSuccess())
	{
		if (bDownloaded && Result.Error == Loader::ELoadError::Incompatible &&
		    (!Job.Providers.IsEmpty() || !Job.Candidates.IsEmpty()))
		{
			IFileManager::Get().Delete(*Job.Destination, false, false, true);
			Job.Destination.Reset();
			Job.LastFailure.ErrorCode = TEXT("Incompatible");
			Job.LastFailure.Error = Result.Detail;
			if (Job.Candidates.IsEmpty())
			{
				FindSource();
			}
			else
			{
				Fetch();
			}
			return;
		}
		Reject(Result.Error == Loader::ELoadError::Incompatible ? TEXT("Incompatible") : TEXT("InvalidArchive"),
		       MoveTemp(Result.Detail));
		return;
	}
	if (!Package.Guid.IsValid() || (Job.Selected.Guid.IsValid() && Job.Selected.Guid != Package.Guid) ||
	    (!Job.Selected.Version.IsEmpty() && Job.Selected.Version != Package.Version) ||
	    !Job.Current.Versions.Contains(Package.Version))
	{
		Reject(TEXT("IdentityMismatch"), TEXT("The package does not match the requested GUID or version."));
		return;
	}
	if (const auto* Pin = Job.Pins.Find(Package.Guid); Pin && *Pin != Package.Version)
	{
		Reject(TEXT("VersionLocked"), TEXT("This release is excluded by an active version lock."));
		return;
	}
	Job.Selected.Guid = Package.Guid;
	Job.Selected.Version = Package.Version;
	if (Job.Selected.ItemId.IsEmpty())
	{
		Job.Selected.ItemId = Package.ModId;
	}
	if (!Job.bInstall)
	{
		FModProviderResult Response;
		Response.bSuccess = true;
		Response.Items.Add(Job.Selected);
		Response.FilePath = Job.Destination;
		Cached.Add(Job.Id, FCachedDownload{Job.Selected, MoveTemp(Job.Destination)});
		Job.Destination.Reset();
		Finish(Active, MoveTemp(Response));
		return;
	}
	if (Job.Ready.IsEmpty())
	{
		Job.Root = Package.Guid;
	}
	auto& Entry = Job.Ready.AddDefaulted_GetRef();
	Entry.Package = MoveTemp(Package);
	Entry.Source = Job.Selected;
	Entry.Existing = Existing;
	Entry.StagingFile = MoveTemp(Job.Destination);
	Job.Destination.Reset();
	FString Error;
	if (!AddRequirements(Entry.Package, Error))
	{
		Reject(TEXT("DependencyConflict"), MoveTemp(Error));
		return;
	}
	if (Job.Pending.IsEmpty())
	{
		PrepareCommit();
		return;
	}
	Job.Current = MoveTemp(Job.Pending[0]);
	Job.Pending.RemoveAt(0);
	ResolveNext();
}

void FTransferQueue::PrepareCommit()
{
	TArray<const Loader::FMountedPackage*> Packages;
	for (const auto& Entry : Active->Ready)
	{
		Packages.Add(&Entry.Package);
	}
	FString Error;
	if (!Loader::ResolvePackageOrder(Packages, {}, Active->Order, Error))
	{
		Reject(TEXT("DependencyConflict"), MoveTemp(Error));
		return;
	}
	const auto CurrentPins = GetPinnedVersions();
	for (const auto& Entry : Active->Ready)
	{
		const auto* Pin = CurrentPins.Find(Entry.Package.Guid);
		if (Pin && *Pin != Entry.Package.Version)
		{
			Reject(TEXT("VersionLocked"), TEXT("Profile version locks changed during download."));
			return;
		}
	}
	Active->bCommitting = true;
	CommitNext();
}

void FTransferQueue::CommitNext()
{
	const auto Job = Active;
	const auto Installed = GetInstallations();
	while (!Job->Order.IsEmpty())
	{
		const auto& Entry = Job->Ready[Job->Order[0]];
		Job->Order.RemoveAt(0);
		const auto* Local = Installed.FindByPredicate(
		    [&Entry](const FModInstallation& Item)
		    {
			    return Item.Guid == Entry.Package.Guid && Item.Version == Entry.Package.Version &&
			           IFileManager::Get().FileExists(*Item.Path);
		    });
		if (Local)
		{
			if (Job->Root == Local->Guid)
			{
				Job->RootInstallation = *Local;
			}
			continue;
		}
		// The installation service owns the final copy and checks the archive again after copying.
		// Keep the job alive through completion even if the initiating game instance shuts down.
		InstallDownload(Entry.StagingFile, Entry.Source.Provider, Entry.Source.ItemId,
		                [Self = AsShared(), Job](bool bSuccess, FModInstallation Item, FString Error)
		                {
			                if (!bSuccess)
			                {
				                // Never roll back pre-existing installations or remove a file that became active.
				                for (int32 Index = Job->Committed.Num() - 1; Index >= 0; --Index)
				                {
					                const auto& Previous = Job->Committed[Index];
					                FString Detail;
					                if (!RemoveInstallation(Previous.Guid, Previous.Version, Detail))
					                {
						                Error += TEXT(" ") + Detail;
					                }
				                }
				                Self->Reject(TEXT("InstallFailed"), MoveTemp(Error));
				                return;
			                }
			                if (Item.Guid == Job->Root)
			                {
				                Job->RootInstallation = Item;
			                }
			                Job->Committed.Add(MoveTemp(Item));
			                Self->CommitNext();
		                });
		return;
	}
	FModProviderResult Complete;
	Complete.bSuccess = true;
	Complete.FilePath = Job->RootInstallation.Path;
	Complete.Items.Add(Job->Ready[0].Source);
	Finish(Job, MoveTemp(Complete), Job->RootInstallation);
}
} // namespace Mod::Management
