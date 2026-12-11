// Copyright (c) 2026 Nelaric Contributors
/** @file Actor.h
 * @brief Provides the actor used to exercise native test exports.
 * @details Part of the TestSuite integration infrastructure.
 */
#pragma once
#include "ModTestRegistry.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "ModAPIHostSubsystem.h"
#include "ModTestActor.h"
#include "UnitTests.modviews.h"
#include "UnitTests.modabi.h"
/// Provides fixtures and case registration for native integration tests.
namespace Mod::Tests
{
/// Type used for fixture traits in native integration cases.
using FFixtureTraits = API::TBindingTraits<AModTestActor>;

/// Provides actor fixture support for native integration cases.
struct FActorFixture
{
	/// World whose extension or API state is being accessed.
	FTestWorld World{true};
	/// Address of the host accessed through the actor fixture.
	UModAPIHostSubsystem* Host = nullptr;
	/// Address of the actor accessed through the actor fixture.
	AModTestActor* Actor = nullptr;
	/// Records the scope selected for the actor fixture.
	API::FScope Scope;
	/// Provider that contributes the selected service or API.
	API::FRegistration Provider;
	/// Records the caller selected for the actor fixture.
	API::FCaller Caller;

	/** @brief Opens the test used by the actor fixture.
	 * @param Test Test supplied for the current operation.
	 * @param Permissions Permissions supplied for the current operation.
	 * @tparam T Value type carried or operated on by this template.
	 * @return Whether the actor fixture accepted the requested operation.
	 */
	template <class T = AModTestActor>
	bool Open(FAutomationTestBase& Test, TSet<FName> Permissions = {FName(TEXT("TestWrite"))})
	{
		Host = World.GetGameInstance()->GetSubsystem<UModAPIHostSubsystem>();
		Actor = World.Get().SpawnActor<T>();
		if (!Test.TestNotNull(TEXT("Native host subsystem"), Host) ||
		    !Test.TestNotNull(TEXT("Spawn exported Actor"), Actor))
		{
			return false;
		}
		Actor->DispatchBeginPlay();
		return Take(Test, TEXT("Find World scope"), Host->FindOrOpenWorldScope(&World.Get()), Scope) &&
		       Take(Test, TEXT("Register real Actor provider"),
		            Host->RegisterWorldProvider(FFixtureTraits::TypeId(), Actor), Provider) &&
		       Take(Test, TEXT("Issue authorized caller"),
		            Host->GetRegistry()->CreateCaller(Scope, MoveTemp(Permissions)), Caller);
	}

	/** @brief Handles view for the actor fixture.
	 * @return Computed result for view.
	 */
	auto View()
	{
		return API::BindView<AModTestActor>(*Host->GetRegistry(), Caller);
	}
};

/// Provides native actor support for native integration cases.
struct FNativeActor
{
	/// Records the caller selected for the native actor.
	API::FWorldCaller Caller;
	/// Records the table selected for the native actor.
	UMF_UnitTests_Common_FHostAPIV1 Table{};
	/** @brief Opens the f used by the native actor.
	 * @param T Automation test base supplied to the native actor.
	 * @param F F supplied for the current operation.
	 * @param Permissions Permissions supplied for the current operation.
	 * @return Whether the native actor accepted the requested operation.
	 */
	bool Open(FAutomationTestBase& T, FActorFixture& F, TSet<FName> Permissions = {FName(TEXT("TestWrite"))})
	{
		auto Query = reinterpret_cast<decltype(&UMF_UnitTests_Common_GetHostAPIV1)>(
		    API::FNativeAccess::FindHostQuery(TEXT("Common"), TEXT("UMF_UnitTests_Common_GetHostAPIV1")));
		return Take(T, TEXT("Open live native caller"),
		            F.Host->OpenWorldCaller(&F.World.Get(), FFixtureTraits::TypeId(), FFixtureTraits::Signature,
		                                    MoveTemp(Permissions)),
		            Caller) &&
		       T.TestTrue(TEXT("Resolve generated provider table"),
		                  Query && Query(UE_UMF_UNITTESTS_ABI_VERSION, sizeof(Table), UE_UMF_UNITTESTS_ABI_HASH,
		                                 &Table) == 0u);
	}
};
} // namespace Mod::Tests
