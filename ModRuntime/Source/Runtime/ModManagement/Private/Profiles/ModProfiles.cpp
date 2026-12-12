// Copyright (c) 2026 Nelaric Contributors
/** @file ModProfiles.cpp
 * @brief Shares startup and live profile choices across ModManagement.
 */
#include "ModProfiles.h"

#include "Misc/ConfigCacheIni.h"
#include "ModGameConfig.h"
#include "ModManagementSubsystem.h"
#include "Modules/ModuleManager.h"
#include "ProfileRuntime.h"
#include "Templates/UnrealTemplate.h"

DEFINE_LOG_CATEGORY_STATIC(LogModProfiles, Log, All);

namespace Mod::Management
{
namespace Profiles
{
namespace
{
bool LoadAtStartup()
{
	return !GConfig || GConfig->GetBoolOrDefault(TEXT("ModLoader"), TEXT("bLoadAtStartup"), true, Mod::GameModIni());
}

FModManagementResult Busy()
{
	return {EModManagementStatus::Busy, TEXT("Mod management is busy or the GameInstance is closing.")};
}

bool SameSelection(const FPlan& Left, const FPlan& Right)
{
	if (Left.Items.Num() != Right.Items.Num())
	{
		return false;
	}
	for (int32 Index = 0; Index < Left.Items.Num(); ++Index)
	{
		const auto& A = Left.Items[Index];
		const auto& B = Right.Items[Index];
		if (A.Package.ArchiveSha256 != B.Package.ArchiveSha256 || A.Installation.Path != B.Installation.Path)
		{
			return false;
		}
	}
	return true;
}

FModManagementResult ProjectRemoval(FGuid Guid, const FString& Version, FPlan& Remaining)
{
	if (!Guid.IsValid() || Version.IsEmpty())
	{
		return {EModManagementStatus::InvalidInput, TEXT("A GUID and exact installed version are required.")};
	}
	const auto Installed = GetInstallations();
	auto Projected = Installed;
	if (!Projected.RemoveAll([&](const FModInstallation& Item)
	                         { return Item.bManaged && Item.Guid == Guid && Item.Version == Version; }))
	{
		return {EModManagementStatus::NotFound, TEXT("The requested managed installation was not found.")};
	}

	const auto& Preferences = Store();
	const int32 Active = Preferences.ActiveIndex();
	const bool bCheckLocks = Distribution::GetSettings().bEnableVersionManagement;
	for (int32 Index = 0; Index < Preferences.Profiles.Num(); ++Index)
	{
		const auto& Profile = Preferences.Profiles[Index];
		const auto* Entry = FindEntry(Profile, Guid);
		if (bCheckLocks && Entry && Entry->PinnedVersion == Version)
		{
			return {EModManagementStatus::Conflict, TEXT("Version locked by profile ") + Profile.Name};
		}
		if (Index == Active || !(Entry ? Entry->bEnabled : Profile.bEnableByDefault))
		{
			continue;
		}
		// An already incomplete inactive profile must not block unrelated
		// repairs. Protect any inactive plan that currently resolves.
		FPlan Trial;
		const auto& Host = Runtime().HostPolicy.Selection;
		const auto After = Resolve(Projected, Profile, Host, Trial);
		if (After.Status != EModManagementStatus::Success &&
		    Resolve(Installed, Profile, Host, Trial).Status == EModManagementStatus::Success)
		{
			return {EModManagementStatus::Conflict, Profile.Name + TEXT(": ") + After.Message};
		}
	}
	return ResolveActive(Preferences, Projected, Remaining);
}
} // namespace

FRuntime& Runtime()
{
	static FRuntime Shared;
	return Shared;
}

FModManagementResult ResolveActive(const FStore& Preferences, const TArray<FModInstallation>& Installed, FPlan& Plan)
{
	if (!Preferences.ReadError.IsEmpty())
	{
		Plan.Items.Reset();
		return {EModManagementStatus::StorageError, Preferences.ReadError};
	}
	return Resolve(Installed, Preferences.Profiles[Preferences.ActiveIndex()], Runtime().HostPolicy.Selection, Plan);
}

void FRuntime::Attach(UModManagementSubsystem& Owner)
{
	Instances.AddUnique(&Owner);
	if (Instances.Num() != 1)
	{
		return;
	}
	InventoryHandle = OnInstallationsChanged().AddRaw(this, &FRuntime::InventoryChanged);
	auto& Module = Loader::IModLoaderModule::Get();
	StartupHandle = Module.OnLoadCompleted().AddRaw(this, &FRuntime::Loaded);
	if (Module.HasCompletedStartup() && !PendingActivation)
	{
		const auto Results = Module.GetStartupResults();
		Loaded(Loader::ELoadOrigin::Startup, FString(), Results);
	}
}

void FRuntime::Detach(UModManagementSubsystem& Owner)
{
	Instances.RemoveAll([&Owner](const auto& Instance) { return !Instance.IsValid() || Instance.Get() == &Owner; });
	if (PendingActivation && (Instances.IsEmpty() || (bSessionClosed && PendingActivation->Owner.Get() == &Owner)))
	{
		if (auto* Module = FModuleManager::GetModulePtr<Loader::IModLoaderModule>(TEXT("ModLoader")))
		{
			Module->CancelProfileLoad();
		}
		PendingActivation.Reset();
		bSessionClosed = false;
		LastResult = {EModManagementStatus::RuntimeError, TEXT("The GameInstance closed during asset preparation.")};
	}
	if (Instances.IsEmpty())
	{
		FTSTicker::RemoveTicker(DeferredInventory);
		DeferredInventory.Reset();
		bInventoryChanged = false;
		// During shutdown the inventory may already have cleared its delegates. Do not reload it.
		if (FModuleManager::Get().IsModuleLoaded(TEXT("ModManagement")))
		{
			OnInstallationsChanged().Remove(InventoryHandle);
		}
		if (auto* Module = FModuleManager::GetModulePtr<Loader::IModLoaderModule>(TEXT("ModLoader")))
		{
			Module->OnLoadCompleted().Remove(StartupHandle);
		}
	}
}

bool FRuntime::CanEdit(const UModManagementSubsystem& Owner) const
{
	return !bChanging && !PendingActivation &&
	       Instances.ContainsByPredicate([&Owner](const auto& Instance) { return Instance.Get() == &Owner; }) &&
	       !Loader::IModLoaderModule::Get().GetContentPreparationProgress().IsPending();
}

void FRuntime::Notify(bool bProfiles, bool bActivation)
{
	const bool bInventory = bInventoryChanged;
	bInventoryChanged = false;
	// A recipient may tear down its GameInstance during any broadcast.
	const auto Recipients = Instances;
	for (const auto& Instance : Recipients)
	{
		if (bInventory && Instance.IsValid() && Instances.Contains(Instance))
		{
			Instance->OnInstallationsChanged.Broadcast();
		}
		if (bProfiles && Instance.IsValid() && Instances.Contains(Instance))
		{
			Instance->OnProfilesChanged.Broadcast();
		}
		if (bActivation && Instance.IsValid() && Instances.Contains(Instance))
		{
			Instance->OnActivationChanged.Broadcast(LastResult);
		}
	}
}

void FRuntime::Loaded(Loader::ELoadOrigin Origin, const FString&, TConstArrayView<Loader::FLoadResult> Results)
{
	if (Origin == Loader::ELoadOrigin::Profile && PendingActivation &&
	    !Loader::IModLoaderModule::Get().GetContentPreparationProgress().IsPending())
	{
		TGuardValue<bool> Changing(bChanging, true);
		auto Activation = MoveTemp(PendingActivation.GetValue());
		PendingActivation.Reset();
		LastResult = FinishActivation(Activation, Results);
		Notify(false, true);
		return;
	}
	if (Origin != Loader::ELoadOrigin::Startup || !bHasPolicy)
	{
		return;
	}
	TGuardValue<bool> Changing(bChanging, true);
	for (const auto& Result : Results)
	{
		if (Result.IsSuccess())
		{
			ManagedIds.Add(Result.Package.ModId);
		}
		else if (LastResult.Status == EModManagementStatus::Success)
		{
			LastResult.Status = Result.Error == Loader::ELoadError::RestartRequired
			                        ? EModManagementStatus::PendingRestart
			                        : EModManagementStatus::RuntimeError;
			LastResult.Message = Result.Detail;
		}
	}
	Notify(false, true);
}

FModManagementResult FRuntime::Activate(UModManagementSubsystem& Owner, FPlan&& Plan, EActivationSource Source)
{
	Desired = MoveTemp(Plan);
	if (!bHasPolicy || !Loader::IModLoaderModule::Get().HasCompletedStartup())
	{
		return {EModManagementStatus::PendingRestart, TEXT("Waiting for the host's startup policy.")};
	}
	return Transition(Owner, Desired, Source);
}

void FRuntime::InventoryChanged()
{
	if (DeferredInventory.IsValid())
	{
		return;
	}
	if (bChanging || PendingActivation || Loader::IModLoaderModule::Get().GetContentPreparationProgress().IsPending())
	{
		// Re-resolve the latest inventory once, outside the load-completion
		// broadcast. It must not replace the outcome of the running batch.
		DeferredInventory =
		    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FRuntime::RetryInventory));
		return;
	}
	RefreshInventory(false);
}

bool FRuntime::RetryInventory(float)
{
	if (bChanging || PendingActivation || Loader::IModLoaderModule::Get().GetContentPreparationProgress().IsPending())
	{
		return true;
	}
	DeferredInventory.Reset();
	if (!Instances.IsEmpty())
	{
		RefreshInventory(true);
	}
	return false;
}

void FRuntime::RefreshInventory(bool bDeferred)
{
	TGuardValue<bool> Changing(bChanging, true);
	bInventoryChanged = true;
	FPlan Plan;
	auto Resolution = ResolveActive(Store(), GetInstallations(), Plan);
	// The startup discovery notification often describes exactly the
	// selection just prepared. Do not retry a failed build as a side effect.
	if ((bDeferred || LastResult.Status == EModManagementStatus::RuntimeError) &&
	    Resolution.Status == EModManagementStatus::Success && SameSelection(Plan, Desired))
	{
		Desired = MoveTemp(Plan);
		Notify(false, false);
		return;
	}
	LastResult = MoveTemp(Resolution);
	if (LastResult.Status == EModManagementStatus::Success && LoadAtStartup() && bHasPolicy && !Instances.IsEmpty() &&
	    Instances[0].IsValid())
	{
		LastResult = Activate(*Instances[0].Get(), MoveTemp(Plan), EActivationSource::Inventory);
	}
	else
	{
		Desired = MoveTemp(Plan);
	}
	Notify(false, !PendingActivation.IsSet());
}

FModManagementResult FRuntime::Commit(UModManagementSubsystem& Owner, FStore&& Updated, EChange Change)
{
	if (!CanEdit(Owner))
	{
		return Busy();
	}
	TGuardValue<bool> Changing(bChanging, true);
	FPlan Plan;
	if (Change == EChange::Activate)
	{
		const auto Result = ResolveActive(Updated, GetInstallations(), Plan);
		if (Result.Status != EModManagementStatus::Success)
		{
			return Result;
		}
	}
	const auto Saved = WriteStore(Updated);
	if (Saved.Status != EModManagementStatus::Success)
	{
		return Saved;
	}
	Store() = MoveTemp(Updated);
	if (Change == EChange::Activate)
	{
		LastResult = Activate(Owner, MoveTemp(Plan), EActivationSource::Request);
	}
	Notify(true, Change == EChange::Activate);
	return Change == EChange::Activate ? LastResult : Saved;
}

FModManagementResult FRuntime::Apply(UModManagementSubsystem& Owner)
{
	if (!CanEdit(Owner))
	{
		return Busy();
	}
	TGuardValue<bool> Changing(bChanging, true);
	FPlan Plan;
	LastResult = ResolveActive(Store(), GetInstallations(), Plan);
	if (LastResult.Status == EModManagementStatus::Success)
	{
		LastResult = Activate(Owner, MoveTemp(Plan), EActivationSource::Request);
	}
	else
	{
		Desired.Items.Reset();
	}
	Notify(false, true);
	return LastResult;
}

FModManagementResult FRuntime::Remove(UModManagementSubsystem& Owner, FGuid Guid, const FString& Version)
{
	if (!CanEdit(Owner))
	{
		return Busy();
	}
	TGuardValue<bool> Changing(bChanging, true);
	FPlan Remaining;
	const auto Validated = ProjectRemoval(Guid, Version, Remaining);
	if (Validated.Status != EModManagementStatus::Success)
	{
		return Validated;
	}
	const auto Mounted = Loader::IModLoaderModule::Get().GetMountedPackages();
	const bool bInUse = Mounted.ContainsByPredicate([&](const auto& Package)
	                                                { return Package.Guid == Guid && Package.Version == Version; });
	if (bInUse && (!bHasPolicy || !ManagedIds.Contains(ModKey(Guid))))
	{
		return {EModManagementStatus::Conflict, TEXT("A host-managed session owns this installation.")};
	}
	if (bInUse)
	{
		// Uninstallation cannot commit while the target is still in use.
		// Keep the actual installation and its preference on deferral.
		const auto Released = Transition(Owner, Remaining, EActivationSource::Request);
		if (Released.Status != EModManagementStatus::Success)
		{
			LastResult = Transition(Owner, Desired, EActivationSource::Request);
			Notify(false, true);
			return {EModManagementStatus::Conflict, TEXT("Cannot release the installed version. ") + Released.Message};
		}
	}
	FString Error;
	if (!RemoveInstallation(Guid, Version, Error))
	{
		if (bInUse)
		{
			LastResult = Transition(Owner, Desired, EActivationSource::Request);
			Notify(false, true);
		}
		return {EModManagementStatus::StorageError, MoveTemp(Error)};
	}
	LastResult = Activate(Owner, MoveTemp(Remaining), EActivationSource::Request);
	Notify(false, true);
	return LastResult;
}
} // namespace Profiles

void SelectPackages(const TArray<FModInstallation>& Installed, TArray<FString>& OutPaths, Loader::FLoadPolicy& Policy)
{
	auto& State = Profiles::Runtime();
	// Preserve the original host policy for all later changes. Carrying
	// forward a narrowed enabled set would prevent re-enabling a package.
	State.HostPolicy = Policy;
	State.PendingActivation.Reset();
	State.bHasPolicy = true;
	State.bSessionClosed = false;
	State.ManagedIds.Reset();
	State.Draining.Reset();
	OutPaths.Reset();
	State.LastResult = Profiles::ResolveActive(Profiles::Store(), Installed, State.Desired);
	if (State.LastResult.Status != EModManagementStatus::Success)
	{
		UE_LOG(LogModProfiles, Error, TEXT("Cannot resolve the startup profile: %s"), *State.LastResult.Message);
		return;
	}
	if (!Profiles::LoadAtStartup())
	{
		return;
	}
	State.Desired.Narrow(Policy);
	for (const auto& Item : State.Desired.Items)
	{
		OutPaths.Add(Item.Installation.Path);
	}
}

TArray<FModInstallation> GetSelectedInstallations()
{
	return Profiles::Runtime().Desired.Selected();
}

TMap<FGuid, FString> GetPinnedVersions()
{
	TMap<FGuid, FString> Pins;
	if (Distribution::GetSettings().bEnableVersionManagement)
	{
		const auto& Preferences = Profiles::Store();
		for (const auto& Entry : Preferences.Profiles[Preferences.ActiveIndex()].Mods)
		{
			if (!Entry.PinnedVersion.IsEmpty())
			{
				Pins.Add(Entry.Guid, Entry.PinnedVersion);
			}
		}
	}
	for (const auto& Lock : Profiles::Runtime().HostPolicy.Selection.Archives)
	{
		FGuid Guid;
		if (FGuid::ParseExact(Lock.Key, EGuidFormats::Digits, Guid) && Guid.IsValid() && Lock.Value.Contains(TEXT(".")))
		{
			Pins.Add(Guid, Lock.Value);
		}
	}
	return Pins;
}
} // namespace Mod::Management
