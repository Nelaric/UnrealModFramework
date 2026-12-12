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
		// The same published version can be replaced on disk. Keep the
		// current mount only while its authenticated archive is unchanged.
		const bool bReplacing = Target && (!Package.IsSameRevision(Target->Package) ||
		                                   Package.ArchiveSha256 != Target->Package.ArchiveSha256);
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

} // namespace

FModManagementResult FinishActivation(const FProfileActivation& Activation,
                                      TConstArrayView<Loader::FLoadResult> Results)
{
	auto& State = Runtime();
	FModManagementResult Outcome;
	for (const auto& Result : Results)
	{
		if (Result.IsSuccess())
		{
			State.ManagedIds.Add(Result.Package.ModId);
		}
		else if (Outcome.Status == EModManagementStatus::Success)
		{
			const bool bDeferred =
			    Result.Error == Loader::ELoadError::Busy || Result.Error == Loader::ELoadError::RestartRequired;
			Outcome = {bDeferred ? EModManagementStatus::PendingRestart : EModManagementStatus::RuntimeError,
			           Result.Detail};
		}
	}
	if (Outcome.Status != EModManagementStatus::Success)
	{
		return Outcome;
	}
	if (Results.Num() != Activation.ExpectedCount)
	{
		return {EModManagementStatus::RuntimeError, TEXT("The loader returned an incomplete package set.")};
	}
	if (State.bSessionClosed)
	{
		// The GameInstance may have closed during a synchronous callback
		// or while the asynchronous preparation was in flight.
		auto* Owner = Activation.Owner.Get();
		auto* Game = Owner ? Owner->GetGameInstance() : nullptr;
		auto* Host = IsValid(Game) ? Game->GetSubsystem<UModAPIHostSubsystem>() : nullptr;
		FString Error;
		if (!IsValid(Host) || Game->GetSubsystem<UModManagementSubsystem>() != Owner ||
		    !Host->StartExtensionSession(Activation.Policy.Selection, Activation.Policy.Grants, Error))
		{
			return {EModManagementStatus::RuntimeError,
			        Error.IsEmpty() ? TEXT("The GameInstance closed during activation.") : MoveTemp(Error)};
		}
		State.bSessionClosed = false;
	}
	return {};
}

FModManagementResult Transition(UModManagementSubsystem& Owner, const FPlan& Plan, EActivationSource Source)
{
	auto& Module = Loader::IModLoaderModule::Get();
	auto& State = Runtime();
	// Never retire a live session while a different batch still owns the
	// next dependency order and will publish its own terminal result.
	if (State.PendingActivation || Module.GetContentPreparationProgress().IsPending())
	{
		return {EModManagementStatus::Busy, TEXT("A Mod asset batch is still being prepared.")};
	}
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

	FProfileActivation Activation;
	Activation.Owner = &Owner;
	Activation.Policy = State.HostPolicy;
	Plan.Narrow(Activation.Policy);
	Activation.ExpectedCount = Changes.Paths.Num();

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
	TArray<Loader::FLoadResult> Results;
	if (!Changes.Paths.IsEmpty())
	{
		if (Source == EActivationSource::Inventory)
		{
			if (Module.BeginProfileLoad(Changes.Paths, Activation.Policy, Results))
			{
				if (!Activation.Owner.IsValid() || !IsValid(Game) ||
				    Game->GetSubsystem<UModManagementSubsystem>() != &Owner)
				{
					Module.CancelProfileLoad();
					return {EModManagementStatus::RuntimeError, TEXT("The GameInstance closed during activation.")};
				}
				State.PendingActivation.Emplace(MoveTemp(Activation));
				return {EModManagementStatus::Busy, TEXT("Preparing the selected Mod assets.")};
			}
		}
		else
		{
			Results = Module.LoadPackageSet(Changes.Paths, Activation.Policy);
		}
	}
	return FinishActivation(Activation, Results);
}
} // namespace Mod::Management::Profiles
