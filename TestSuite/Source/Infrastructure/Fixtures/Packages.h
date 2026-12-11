// Copyright (c) 2026 Nelaric Contributors
/** @file Packages.h
 * @brief Provides the packages used by loader integration tests.
 * @details Part of the TestSuite integration infrastructure.
 */
#pragma once
#include "Misc/AutomationTest.h"
#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/PackageName.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "Containers/Ticker.h"
#include "Misc/ScopeExit.h"
#include "ModLoader.h"
#include "ModTestActor.h"
#include "ModTestWorld.h"
#include "ModAPIHostSubsystem.h"
#include "ModExtensionSubsystem.h"
#include "UnitTests.modviews.h"
namespace Mod::Tests::Packages
{
using namespace Loader;
/** @brief Handles env for the packages.
 * @param Key Key used to identify the entry within the current scope.
 * @return Text result for env.
 */
inline FString Env(const TCHAR* Key)
{
	return FPlatformMisc::GetEnvironmentVariable(Key);
}
/** @brief Handles watched directory for the packages.
 * @return Text result for watched directory.
 */
inline FString WatchedDirectory()
{
#if PLATFORM_MAC
	return FPaths::Combine(FPlatformProcess::UserSettingsDir(), FApp::GetProjectName(), TEXT("Mods"));
#else
	return Env(TEXT("UMF_TEST_WATCH"));
#endif
}
/** @brief Handles hook ID for the packages.
 * @return Text result for hook ID.
 */
inline const FName HookId(TEXT("hook/ue.common.modtestactor/change-value"));
/** @brief Handles grants for the packages.
 * @return Sequence of text result for grants.
 */
inline TSet<FName> Grants()
{
	return {HookId, TEXT("hook/ue.common.modtestactor/change-value.ModifyInputs"), TEXT("TestWrite"),
	        TEXT("Content.testsuite.classes"), TEXT("TestPatch")};
}
/// Provides candidates support for native integration cases.
struct FCandidates
{
	/// Records the loader selected for the candidates.
	IModLoaderModule& Loader = IModLoaderModule::Get();
	/// Records the policy selected for the candidates.
	FLoadPolicy Policy;
	/// Filesystem location for directory used by the candidates.
	FString Directory = Env(TEXT("UMF_TEST_CANDIDATES"));
	/// Collection of names tracked by the candidates.
	TArray<FString> Names;
	/** @brief Reads the candidates used by native integration cases.
	 * @param T Automation test base supplied to the candidates.
	 * @return Whether the candidates accepted the requested operation.
	 */
	bool Read(FAutomationTestBase& T)
	{
		IFileManager::Get().FindFiles(Names, *(Directory / TEXT("*.mod")), true, false);
		Names.Sort();
		Policy.bEnforcePackageAllowlist = true;
		for (const auto& File : Names)
		{
			FString Name = FPaths::GetBaseFilename(File);
			auto Hash = Env(*(TEXT("UMF_TEST_HASH_") + Name.ToUpper()));
			if (!Hash.IsEmpty())
				Policy.TrustedPackageSha256.Add(Hash);
			Policy.Grants.Add(Name.ToLower(), Grants());
		}
		return T.TestTrue(TEXT("Real archive directory has input"), Names.Num() > 0);
	}
	/** @brief Mounts the candidate packages for the current loader case.
	 * @param T Automation test base supplied to the candidates.
	 * @return True when the fixture packages mount successfully.
	 */
	bool Mount(FAutomationTestBase& T)
	{
		auto Results = Loader.LoadDirectory(Directory, Policy);
		if (!T.TestEqual(TEXT("One result per candidate"), Results.Num(), Names.Num()))
			return false;
		for (auto& R : Results)
		{
			if (!T.TestTrue(*FString::Printf(TEXT("Mount %s (%s)"), *R.Path, *R.Detail), R.IsSuccess()))
				return false;
			if (!T.TestEqual(TEXT("Mounted exact approved digest"), R.Package.ArchiveSha256,
			                 Env(*(TEXT("UMF_TEST_HASH_") + R.Package.ModId.ToUpper()))))
				return false;
		}
		return true;
	}
	/** @brief Returns the world policy associated with the candidates.
	 * @return World policy result for world policy.
	 */
	Extension::FWorldPolicy WorldPolicy()
	{
		Extension::FWorldPolicy P;
		P.Selection.Enabled = TSet<FString>{};
		for (const auto& N : Names)
		{
			FString Id = FPaths::GetBaseFilename(N).ToLower();
			P.Selection.Enabled.GetValue().Add(Id);
			P.Selection.Required.Add(Id);
			P.Grants.Add(Id, Grants());
		}
		return P;
	}
};
/// Waits for the package watcher on game-thread ticks without re-entry.
class FWatchRemoval final : public IAutomationLatentCommand
{
public:
	/** @brief Initializes a watch removal for native integration cases.
	 * @param In In supplied for the current operation.
	 * @param C C supplied for the current operation.
	 * @param Case Case supplied for the current operation.
	 */
	FWatchRemoval(FAutomationTestBase& In, FCandidates& C, const FString& Case)
	    : T(In), Loader(C.Loader), Policy(C.Policy), Src(C.Directory / C.Names[0]),
	      Id(FPaths::GetBaseFilename(C.Names[0]).ToLower()), Live(WatchedDirectory() / C.Names[0]),
	      bHold(Case == TEXT("PackageUnloadWithReference"))
	{
	}
	/// Releases resources owned by the watch removal.
	~FWatchRemoval()
	{
		if (Delegate.IsValid())
			Loader.OnBeforeUnload().Remove(Delegate);
	}
	/** @brief Updates the watch removal for native integration cases.
	 * @return True on success, or false when the operation cannot complete.
	 */
	bool Update() override
	{
		const double Now = FPlatformTime::Seconds();
		if (Phase == 0)
		{
			if (!T.TestTrue(TEXT("Watch only the private stage"),
			                FPaths::IsUnderDirectory(Live, Env(TEXT("UMF_TEST_CASE_ROOT")))) ||
			    !T.TestTrue(TEXT("Prepare the private watched directory"),
			                IFileManager::Get().MakeDirectory(*FPaths::GetPath(Live), true)))
				return true;
			Delegate = Loader.OnBeforeUnload().AddLambda(
			    [this](const FMountedPackage& P)
			    {
				    if (P.ModId == Id)
				    {
					    ++Notified;
					    T.TestEqual(TEXT("BeforeUnload identifies exact mounted revision"), P.ArchiveSha256, Digest);
					    T.TestTrue(TEXT("Cooked asset remains accessible during BeforeUnload"),
					               FPackageName::DoesPackageExist(PackageName));
				    }
			    });
			if (!T.TestEqual(TEXT("Place the valid archive in the watched directory"),
			                 int32(IFileManager::Get().Copy(*Live, *Src)), int32(COPY_OK)))
				return true;
			auto R = Loader.LoadPackage(Live, Policy);
			if (!T.TestTrue(*R.Detail, R.IsSuccess() && !R.Package.PackageNames.IsEmpty()))
				return true;
			PackageName = R.Package.PackageNames[0].ToString();
			Digest = R.Package.ArchiveSha256;
			if (bHold)
			{
				Pin = Loader.PinMountedPackage(Id);
				if (!T.TestTrue(TEXT("Retain live lease"), Pin.IsValid()))
					return true;
			}
			Deadline = Now + 20;
			Settled = Now + 1.25;
			Phase = 1;
			return false;
		}
		if (Now > Deadline)
		{
			T.AddError(
			    FString::Printf(TEXT("Timed out waiting for watcher phase %d, %d notifications"), Phase, Notified));
			return true;
		}
		if (Phase == 1)
		{
			if (Now < Settled)
				return false;
			if (!T.TestTrue(TEXT("Remove private watched source"), IFileManager::Get().Delete(*Live)))
				return true;
			Phase = 2;
			return false;
		}
		if (Phase == 2 && bHold)
		{
			if (Loader.PinMountedPackage(Id).IsValid())
				return false;
			T.TestTrue(TEXT("Held revision remains mounted, before-unload is deferred"),
			           Pin->ArchiveSha256 == Digest && Notified == 0 && FPackageName::DoesPackageExist(PackageName));
			Pin.Reset();
			Phase = 3;
			return false;
		}
		if (Notified == 0 || FPackageName::DoesPackageExist(PackageName))
			return false;
		T.TestEqual(TEXT("Unload callback ran exactly once"), Notified, 1);
		T.TestFalse(TEXT("Unmounted package absent from catalog"), Loader.PinMountedPackage(Id).IsValid());
		return true;
	}

private:
	/// Stores the automation test base used by the watch removal.
	FAutomationTestBase& T;
	/// Records the loader selected for the watch removal.
	IModLoaderModule& Loader;
	/// Records the policy selected for the watch removal.
	FLoadPolicy Policy;
	/// Digest of the digest input.
	FString Src, Id, Live, PackageName, Digest;
	/// Flag consulted when handling hold in the watch removal.
	bool bHold;
	/// Handle retained to remove the delegate callback.
	FDelegateHandle Delegate;
	/// Records the notified selected for the watch removal.
	int32 Phase = 0, Notified = 0;
	/// Records the deadline selected for the watch removal.
	double Deadline = 0, Settled = 0;
	/// Shared pin state used by the watch removal.
	TSharedPtr<const FMountedPackage> Pin;
};
/** @brief Returns the watch removal associated with the packages.
 * @param T Automation test base supplied to the packages.
 * @param C C supplied for the current operation.
 * @param Case Case supplied for the current operation.
 * @return Whether the packages accepted the requested operation.
 */
inline bool WatchRemoval(FAutomationTestBase& T, FCandidates& C, const FString& Case)
{
	FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FWatchRemoval>(T, C, Case));
	return true;
}
/** @brief Returns the functional associated with the packages.
 * @param T Automation test base supplied to the packages.
 * @param Case Case supplied for the current operation.
 * @return True on success, or false when the operation cannot complete.
 */
inline bool Functional(FAutomationTestBase& T, const FString& Case)
{
	FCandidates C;
	if (!C.Read(T))
		return false;
	if (Case == TEXT("ModBeforeUnload") || Case == TEXT("ModUnload") || Case == TEXT("PackageUnloadWithReference"))
		return WatchRemoval(T, C, Case);
	if (!C.Mount(T))
		return false;
	if (Case == TEXT("ModLoading") || Case == TEXT("ModDiscovery") || Case == TEXT("ModDuplicateLoading"))
	{
		for (const auto& N : C.Names)
		{
			auto Id = FPaths::GetBaseFilename(N).ToLower();
			auto P = C.Loader.PinMountedPackage(Id);
			if (!T.TestTrue(TEXT("Verified package in active catalog"),
			                P.IsValid() && !P->PackageRoot.IsEmpty() && P->ModId == Id))
				return false;
			if (Case == TEXT("ModDuplicateLoading"))
			{
				auto Again = C.Loader.LoadPackage(C.Directory / N, C.Policy);
				T.TestTrue(TEXT("Loading identical revision is idempotent"),
				           Again.IsSuccess() && Again.bAlreadyMounted);
				T.TestEqual(
				    TEXT("Exactly one mounted revision"),
				    C.Loader.GetMountedPackages().FilterByPredicate([&](auto& X) { return X.ModId == Id; }).Num(), 1);
			}
		}
		return !T.HasAnyErrors();
	}
	FTestWorld W(true);
	auto* E = W.Get().GetSubsystem<UModExtensionSubsystem>();
	auto* Host = W.GetGameInstance()->GetSubsystem<UModAPIHostSubsystem>();
	if (!E || !Host)
		return false;
	auto* A = W.Get().SpawnActor<AModTestActor>();
	if (!A)
		return false;
	A->DispatchBeginPlay();
	using Traits = API::TBindingTraits<AModTestActor>;
	auto Lease = Host->RegisterWorldProvider(Traits::TypeId(), A);
	if (!T.TestTrue(TEXT("Register host API receiver"), Lease.IsSuccess()))
		return false;
	FString Err;
	if (!E->Prepare(C.WorldPolicy(), Err))
	{
		T.AddError(Err);
		return false;
	}
	if (Case == TEXT("ModHookRegistration"))
	{
		T.TestEqual(TEXT("ModA doubled this input"), A->ChangeValue(10), 120);
		return T.TestEqual(TEXT("Exactly one original commit"), A->GetChangeCalls(), 1);
	}
	if (Case == TEXT("ModEventSubscription"))
	{
		A->ValueChanged(31);
		E->Stop();
		A->ValueChanged(43);
		return true;
	} // Packaged.py checks recipient output.
	if (Case == TEXT("ModIsolation"))
	{
		FTestWorld Other(true);
		auto* Second = Other.Get().GetSubsystem<UModExtensionSubsystem>();
		if (!Second || !Second->Prepare(C.WorldPolicy(), Err))
		{
			T.AddError(Err);
			return false;
		}
		auto* B = Other.Get().SpawnActor<AModTestActor>();
		if (!B)
			return false;
		B->DispatchBeginPlay();
		A->ValueChanged(11);
		B->ValueChanged(22);
		E->Stop();
		B->ValueChanged(44);
		Second->Stop();
		return true;
	}
	T.AddError(FString::Printf(TEXT("Unknown packaged behavior case: %s"), *Case));
	return false;
}
} // namespace Mod::Tests::Packages
