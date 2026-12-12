// Copyright (c) 2026 Nelaric Contributors
// Admits packages once per GameInstance and owns their persistent Mod objects.
#include "ModGameInstanceSession.h"

#include "Misc/Paths.h"
#include "ModBehavior.h"
#include "ModNativeExtension.h"

using namespace Mod::Loader;

namespace
{
// A legacy package can have the same textual key as an unrelated GUID package.
bool SameModIdentity(const FMountedPackage& Left, const FMountedPackage& Right)
{
	return Left.Guid == Right.Guid && Left.ModId == Right.ModId;
}

bool LoadExtensionClasses(const FMountedPackage& Package, TArray<TStrongObjectPtr<UClass>>& Classes, FString& Error)
{
	for (const FString& Path : Package.LifecycleClasses)
	{
		UClass* Class = LoadClass<UObject>(nullptr, *Path);
		if (!Class ||
		    (!Class->IsChildOf(UModInstance::StaticClass()) && !Class->IsChildOf(UModBehavior::StaticClass())) ||
		    Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists) ||
		    !Class->GetPathName().Equals(Path, ESearchCase::IgnoreCase))
		{
			Error = Package.ModId + TEXT(": invalid Mod object class ") + Path;
			return false;
		}
		Classes.Emplace(Class);
	}
	return true;
}

FModLoadNotification DescribeStartup(const FMountedPackage& Package, TConstArrayView<FLoadResult> Results)
{
	FModLoadNotification Notification;
	Notification.ModId = Package.ModId;
	Notification.Version = Package.Version;
	Notification.bSucceeded = true;
	if (const auto* Result =
	        Results.FindByPredicate([&Package](const FLoadResult& Entry)
	                                { return Entry.IsSuccess() && SameModIdentity(Entry.Package, Package); }))
	{
		Notification.InputName = FPaths::GetCleanFilename(Result->Path);
		Notification.bAlreadyMounted = Result->bAlreadyMounted;
		Notification.bStartup = true;
	}
	return Notification;
}
} // namespace

bool FModExtensionSession::SupportsPackage(const FMountedPackage& Package)
{
#if PLATFORM_IOS || PLATFORM_ANDROID
	// Reject the whole selection before opening any native library or starting extension objects.
	if (Package.bDeclaresNative || Package.HasNativeExtension())
	{
		return false;
	}
#endif
	if (!Package.Guid.IsValid())
	{
		return true;
	}
	// Grant lookup, lifecycle callbacks and persistent references share this canonical key.
	return Package.ModId.Equals(Package.Guid.ToString(EGuidFormats::Digits).ToLower(), ESearchCase::CaseSensitive) &&
	       !Package.Version.IsEmpty() && !Package.GameplayRelease.ReleaseId.IsEmpty() &&
	       !Package.GameplayRelease.CompatibilityDigest.IsEmpty();
}

FModExtensionSession::~FModExtensionSession()
{
	ReleaseInstances();
}

bool FModExtensionSession::Start(UGameInstance& Game, const FPackageSelection& Selection,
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
		if (!Result.IsSuccess() && Result.Error != ELoadError::NotSelected && Result.Package.Extensions.bDeclared &&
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
			Error = Lease->ModId + TEXT(": unsupported session package identity or native target.");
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
	return StartPersistentMods(Game, Results, Error);
}

bool FModExtensionSession::StartPersistentMods(UGameInstance& Game, TConstArrayView<FLoadResult> Results,
                                               FString& Error)
{
	Mods.SetNum(Packages.Num());
	for (int32 Index = 0; Index < Packages.Num(); ++Index)
	{
		FMod& Mod = Mods[Index];
		const FMountedPackage& Package = *Packages[Index];
		if (!Package.Extensions.bDeclared)
		{
			continue;
		}
		TArray<TStrongObjectPtr<UClass>> Classes;
		if (!LoadExtensionClasses(Package, Classes, Error))
		{
			return false;
		}
		if (Package.HasNativeExtension())
		{
			Mod.Native = MakeShared<Mod::Extension::FNativeGameInstance>();
			if (!Mod.Native->Open(Package, Error))
			{
				return false;
			}
		}
		const FModLoadNotification Notification = DescribeStartup(Package, Results);
		for (const auto& Class : Classes)
		{
			if (Classes.ContainsByPredicate(
			        [&Class](const auto& Candidate)
			        { return Candidate.Get() != Class.Get() && Candidate->IsChildOf(Class.Get()); }))
			{
				continue;
			}
			auto& Object = Mod.Objects.AddDefaulted_GetRef();
			Object.Class = Class;
			if (Class->IsChildOf(UModInstance::StaticClass()))
			{
				Object.Lifecycle.Reset(NewObject<UModInstance>(&Game, Class.Get()));
				Object.Lifecycle->SetExtensionGameInstance(Package.ModId);
			}
		}
		for (const auto& Object : Mod.Objects)
		{
			if (auto* Instance = Object.Lifecycle.Get())
			{
				const Mod::FScopedModWorld Scope(Instance, nullptr);
				Instance->ExecuteOnModLoadCompleted(Notification);
			}
		}
	}
	return true;
}

bool FModExtensionSession::Matches(const FPackageSelection& Selection, const TMap<FString, TSet<FName>>& Grants,
                                   FString& Error) const
{
	if (Selection.Enabled || !Selection.Required.IsEmpty() || !Selection.Archives.IsEmpty())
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
	for (int32 Index = Mods.Num() - 1; Index >= 0; --Index)
	{
		FMod& Mod = Mods[Index];
		for (int32 Entry = Mod.Objects.Num() - 1; Entry >= 0; --Entry)
		{
			if (auto* Instance = Mod.Objects[Entry].Lifecycle.Get())
			{
				Instance->ReleaseExtensionGameInstance();
			}
		}
		Mod.Native.Reset();
	}
	Mods.Reset();
}
