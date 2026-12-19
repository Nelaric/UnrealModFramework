// Copyright (c) 2026 Nelaric Contributors
/** @file ProfileActivation.cpp
 * @brief Applies ModManagement plans through ModLoader and ModAPI.
 */
#include "ProfileRuntime.h"

#include "Engine/GameInstance.h"
#include "Misc/ConfigCacheIni.h"
#include "ModGameConfig.h"
#include "ModAPIHostSubsystem.h"
#include "ModManagementSubsystem.h"

namespace Mod::Management::Profiles
{
namespace
{
/// A live transition withdraws consumers first and mounts one new batch.
struct FChanges
{
	TArray<FString> Unload;
	TArray<FString> Paths;
	bool bChangesExtensions = false;
};

bool UsesWithdrawnProvider(const Loader::FMountedPackage& Package, const TSet<FString>& Withdrawn)
{
	for (const auto& Need : Package.Extensions.Mods)
	{
		if (Need.bRequired && Withdrawn.Contains(Need.ModId))
		{
			return true;
		}
	}
	for (const auto& Need : Package.Extensions.Services)
	{
		if (Need.bRequired && Withdrawn.Contains(Need.Provider))
		{
			return true;
		}
	}
	return false;
}

bool PrepareChanges(const TArray<Loader::FMountedPackage>& Mounted, const FPlan& Plan, FChanges& Changes,
                    FString& Error)
{
	TArray<const Loader::FMountedPackage*> Packages;
	for (const auto& Package : Mounted)
	{
		Packages.Add(&Package);
	}
	TArray<int32> Order;
	if (!Loader::ResolvePackageOrder(Packages, {}, Order, Error))
	{
		return false;
	}

	// A retained consumer must release its old provider before replacement.
	// Include the transitive consumers, even when their own versions match.
	TSet<FString> Withdrawn;
	TSet<FString> Retained;
	for (int32 Index : Order)
	{
		const auto& Package = Mounted[Index];
		const auto* Target = Plan.Find(Package.ModId);
		const bool bManaged = Runtime().ManagedIds.Contains(Package.ModId);
		// A profile selects the inspected archive, even within one revision.
		const bool bReplacing = Target && !Package.IsSameArchive(Target->Package);
		if (!bReplacing && (Target || !bManaged) && !UsesWithdrawnProvider(Package, Withdrawn))
		{
			Retained.Add(Package.ModId);
			continue;
		}
		if (!bManaged)
		{
			Error = Package.ModId + TEXT(": an independently mounted package prevents this change.");
			return false;
		}
		Withdrawn.Add(Package.ModId);
		Changes.Unload.Add(Package.ModId);
		Changes.bChangesExtensions |= Package.Extensions.bDeclared;
	}
	int32 PreviousRank = INDEX_NONE;
	for (const auto& Item : Plan.Items)
	{
		if (Retained.Contains(Item.Package.ModId) && Item.Package.Extensions.bDeclared)
		{
			const auto* Active = Mounted.FindByPredicate([&Item](const Loader::FMountedPackage& Package)
			                                             { return Package.ModId == Item.Package.ModId; });
			if (Active)
			{
				Changes.bChangesExtensions |= Active->LoadRank < PreviousRank;
				PreviousRank = Active->LoadRank;
			}
		}
		if (!Retained.Contains(Item.Package.ModId))
		{
			Changes.Paths.Add(Item.Installation.Path);
			Changes.bChangesExtensions |= Item.Package.Extensions.bDeclared;
		}
	}
	return true;
}

FModManagementResult ReleasePackages(Loader::IModLoaderModule& Module, const TArray<FString>& Unload)
{
	for (int32 Index = Unload.Num() - 1; Index >= 0; --Index)
	{
		const FString& Id = Unload[Index];
		// A weak reference distinguishes immediate release from withdrawal
		// behind a lease without itself holding the package open.
		TWeakPtr<const Loader::FMountedPackage> Lease = Module.PinMountedPackage(Id);
		FString Error;
		if (!Module.RequestUnload(Id, Error))
		{
			return {EModManagementStatus::PendingRestart, MoveTemp(Error)};
		}
		if (Lease.IsValid())
		{
			Runtime().Draining.Add(Id, MoveTemp(Lease));
			return {EModManagementStatus::PendingRestart, Id + TEXT(": waiting for active package leases to drain.")};
		}
		Runtime().ManagedIds.Remove(Id);
	}
	return {};
}

FModManagementResult MountPackages(Loader::IModLoaderModule& Module, const TArray<FString>& Paths,
                                   const Loader::FLoadPolicy& Policy)
{
	if (Paths.IsEmpty())
	{
		return {};
	}
	const auto Results = Module.LoadPackageSet(Paths, Policy);
	for (const auto& Result : Results)
	{
		if (!Result.IsSuccess())
		{
			const bool bDeferred =
			    Result.Error == Loader::ELoadError::Busy || Result.Error == Loader::ELoadError::RestartRequired;
			return {bDeferred ? EModManagementStatus::PendingRestart : EModManagementStatus::RuntimeError,
			        Result.Detail};
		}
		Runtime().ManagedIds.Add(Result.Package.ModId);
	}
	if (Results.Num() != Paths.Num())
	{
		return {EModManagementStatus::RuntimeError, TEXT("The loader returned an incomplete package set.")};
	}
	return {};
}
} // namespace

FModManagementResult Transition(UModManagementSubsystem& Owner, const FPlan& Plan)
{
	auto& Module = Loader::IModLoaderModule::Get();
	auto& State = Runtime();
	if (Module.IsRestartRequired())
	{
		return {EModManagementStatus::PendingRestart, TEXT("ModLoader requires a process restart.")};
	}
	for (auto It = State.Draining.CreateIterator(); It; ++It)
	{
		if (It.Value().IsValid())
		{
			return {EModManagementStatus::PendingRestart, It.Key() + TEXT(": package leases are still draining.")};
		}
		State.ManagedIds.Remove(It.Key());
		It.RemoveCurrent();
	}

	FChanges Changes;
	FString Error;
	if (!PrepareChanges(Module.GetMountedPackages(), Plan, Changes, Error))
	{
		return {EModManagementStatus::RuntimeError, MoveTemp(Error)};
	}
	if (Changes.Paths.IsEmpty() && Changes.Unload.IsEmpty() && !Changes.bChangesExtensions && !State.bSessionClosed)
	{
		return {};
	}

	UGameInstance* Game = Owner.GetGameInstance();
	UModAPIHostSubsystem* Host = Game ? Game->GetSubsystem<UModAPIHostSubsystem>() : nullptr;
	const bool bAutomatic = GConfig && GConfig->GetBoolOrDefault(TEXT("ModLoader"), TEXT("bPrepareWorldAtStartup"),
	                                                             true, Mod::GameModIni());
	if (Changes.bChangesExtensions || !Changes.Unload.IsEmpty() || State.bSessionClosed)
	{
		// One reference belongs to the loader and one to this temporary.
		// Other GameInstances and explicitly managed sessions own their
		// admission policy. Never dismantle a World to force a transition.
		const int32 Sessions = Module.PinPackageSession().GetSharedReferenceCount() - 2;
		if (Sessions > 1 || (Sessions > 0 && (!bAutomatic || !Host)) ||
		    (bAutomatic && Host && !Host->EndExtensionSession()))
		{
			return {EModManagementStatus::PendingRestart, TEXT("The current session is in use. Retry after it ends.")};
		}
		State.bSessionClosed = bAutomatic && Host;
	}

	auto Result = ReleasePackages(Module, Changes.Unload);
	if (Result.Status != EModManagementStatus::Success)
	{
		return Result;
	}
	auto Policy = State.HostPolicy;
	Plan.Narrow(Policy);
	Result = MountPackages(Module, Changes.Paths, Policy);
	if (Result.Status != EModManagementStatus::Success)
	{
		return Result;
	}
	if (State.bSessionClosed)
	{
		// Lifecycle callbacks can tear down the GameInstance while mounting.
		if (!IsValid(Host) || !IsValid(Game) || Game->GetSubsystem<UModAPIHostSubsystem>() != Host ||
		    !Host->StartExtensionSession(Policy.Selection, Policy.Grants, Error))
		{
			return {EModManagementStatus::RuntimeError,
			        Error.IsEmpty() ? TEXT("The GameInstance closed during activation.") : MoveTemp(Error)};
		}
		State.bSessionClosed = false;
	}
	return {};
}
} // namespace Mod::Management::Profiles
