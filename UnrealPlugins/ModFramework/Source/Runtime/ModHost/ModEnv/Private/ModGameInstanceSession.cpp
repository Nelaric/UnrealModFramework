// Copyright (c) 2026 Nelaric Contributors
// Admits packages once per GameInstance and owns their persistent Mod objects.
#include "ModGameInstanceSession.h"

#include "Engine/GameInstance.h"
#include "ModEnvironmentHost.h"
#include "ModServiceDirectory.h"

using namespace Mod::Loader;

namespace
{
// Game Thread only. Scope identities never depend on a UObject address.
uint64 LastSessionScope = 0;

bool SameModIdentity(const FMountedPackage& Left, const FMountedPackage& Right)
{
	return Left.Guid == Right.Guid && Left.ModId == Right.ModId;
}
} // namespace

bool FModExtensionSession::SupportsPackage(const FMountedPackage& Package)
{
	// Grant lookup, lifecycle callbacks and persistent references share this canonical key.
	return Package.Guid.IsValid() &&
	       Package.ModId.Equals(Package.Guid.ToString(EGuidFormats::Digits).ToLower(), ESearchCase::CaseSensitive) &&
	       !Package.Version.IsEmpty() && !Package.GameplayRelease.ReleaseId.IsEmpty() &&
	       !Package.GameplayRelease.CompatibilityDigest.IsEmpty();
}

FModExtensionSession::~FModExtensionSession()
{
	ReleaseInstances();
}

bool FModExtensionSession::Start(UGameInstance& Game, Mod::API::FRegistry& Registry, const FPackageSelection& Selection,
                                 const TMap<FString, TSet<FName>>& Grants, FString& Error)
{
	IModLoaderModule& Loader = IModLoaderModule::Get();
	if (Loader.IsRestartRequired())
	{
		Error = TEXT("Restart the process before starting another Mod session.");
		return false;
	}
	const auto Mounted = Loader.GetMountedPackages();
	if (Mounted.Num() > 128)
	{
		Error = TEXT("The session exceeds the mounted-package limit.");
		return false;
	}
	const auto Results = Loader.GetStartupResults();
	for (const FLoadResult& Result : Results)
	{
		if (Result.Error == ELoadError::PlanRejected && Result.Package.ModId.IsEmpty())
		{
			Error = Result.Detail;
			return false;
		}
		if (!Result.IsSuccess() && Result.Error != ELoadError::NotSelected &&
		    (Result.Package.Extensions.bDeclared || !Result.Package.Implementations.IsEmpty() ||
		     !Result.Package.ProgramFiles.IsEmpty() || Result.Package.bRequiredByHost) &&
		    (!Selection.Enabled || Selection.Enabled->Contains(Result.Package.ModId)) &&
		    !Mounted.ContainsByPredicate([&Result](const auto& Package)
		                                 { return SameModIdentity(Package, Result.Package); }))
		{
			Error = TEXT("Could not start extension package ") + Result.Package.ModId + TEXT(": ") + Result.Detail;
			return false;
		}
	}
	TArray<const FMountedPackage*> Candidates;
	for (const FMountedPackage& Package : Mounted)
	{
		Candidates.Add(&Package);
	}
	TArray<int32> DependencyOrder;
	if (!ResolvePackageOrder(Candidates, Selection, DependencyOrder, Error))
	{
		return false;
	}
	Admission = Loader.PinPackageSession();
	for (const auto& [ModId, Capabilities] : Grants)
	{
		GrantRestrictions.Add(ModId).Emplace(Capabilities);
	}
	for (const int32 Index : DependencyOrder)
	{
		auto Lease = Loader.PinMountedPackage(Mounted[Index].ModId);
		if (!Lease || !SameModIdentity(*Lease, Mounted[Index]))
		{
			Error = TEXT("Package became unavailable: ") + Mounted[Index].ModId;
			return false;
		}
		if (!SupportsPackage(*Lease))
		{
			Error = Lease->ModId + TEXT(": invalid Mod session identity or release.");
			return false;
		}
		auto& Restriction = GrantRestrictions.FindOrAdd(Lease->ModId);
		if (!Restriction && !Lease->bUsePublishedCapabilities)
		{
			Restriction.Emplace(Lease->GrantedCapabilities);
		}
		for (FName Grant : Lease->Extensions.RequiredGrants)
		{
			if (!Grant.IsNone() && Restriction && !Restriction->Contains(Grant))
			{
				Error = Lease->ModId + TEXT(": missing World grant ") + Grant.ToString();
				return false;
			}
		}
		Packages.Add(MoveTemp(Lease));
	}
	return StartPersistentMods(Game, Registry, Error);
}

bool FModExtensionSession::StartPersistentMods(UGameInstance& Game, Mod::API::FRegistry& Registry, FString& Error)
{
	if (LastSessionScope == MAX_uint64)
	{
		Error = TEXT("Cannot allocate a GameInstance environment scope.");
		return false;
	}
	const uint64 ScopeId = ++LastSessionScope;
	Services = MakeShared<Mod::Extension::FServiceDirectory>();
	Mods.SetNum(Packages.Num());
	for (int32 Index = 0; Index < Packages.Num(); ++Index)
	{
		const auto& Package = Packages[Index];
		auto& Program = Mods[Index];
		Program = MakeShared<Mod::Extension::FModProgram>();
		Program->Directory = Services;
		if (!Program->Open(Package.ToSharedRef(), Registry, GrantRestrictions.FindChecked(Package->ModId), Error))
		{
			Error = Package->ModId + TEXT(": ") + Error;
			return false;
		}
	}

	// Do not enter any Mod before all selected backends have prepared.
	for (int32 Index = 0; Index < Mods.Num(); ++Index)
	{
		if (Mods[Index] && !Mods[Index]->Start(Game, ScopeId, Error))
		{
			Error = Packages[Index]->ModId + TEXT(": ") + Error;
			return false;
		}
	}
	if (!Services->Start(*this, Error))
	{
		return false;
	}
	for (int32 Index = 0; Index < Mods.Num(); ++Index)
	{
		if (!Mods[Index]->NotifyStarted(Error))
		{
			Error = Packages[Index]->ModId + TEXT(": ") + Error;
			return false;
		}
	}
	return true;
}

bool FModExtensionSession::Matches(const FPackageSelection& Selection, const TMap<FString, TSet<FName>>& Grants,
                                   FString& Error) const
{
	if (Selection.Enabled || !Selection.Required.IsEmpty() || !Selection.Archives.IsEmpty() ||
	    !Selection.ExpectedArchives.IsEmpty() || !Selection.PreferredOrder.IsEmpty())
	{
		TArray<const FMountedPackage*> Candidates;
		for (const auto& Package : Packages)
		{
			Candidates.Add(Package.Get());
		}
		TArray<int32> Order;
		if (!ResolvePackageOrder(Candidates, Selection, Order, Error))
		{
			return false;
		}
		if (Order.Num() != Candidates.Num())
		{
			Error = TEXT("Changing the selected package set requires a new game session.");
			return false;
		}
	}
	for (const auto& [ModId, Capabilities] : Grants)
	{
		const auto* Current = GrantRestrictions.Find(ModId);
		if (!Current || !Current->IsSet() || Current->GetValue().Num() != Capabilities.Num() ||
		    !Current->GetValue().Includes(Capabilities))
		{
			Error = ModId + TEXT(": changing capability overrides requires a new game session.");
			return false;
		}
	}
	return true;
}

void FModExtensionSession::ReleaseInstances()
{
	Services.Reset();
	for (int32 Index = Mods.Num() - 1; Index >= 0; --Index)
	{
		if (Mods[Index])
		{
			Mods[Index]->Close();
		}
	}
	Mods.Reset();
	Packages.Reset();
	Admission.Reset();
}
