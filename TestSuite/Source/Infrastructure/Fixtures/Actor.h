// Copyright (c) 2026 Nelaric Contributors
#pragma once
#include "ModTestRegistry.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "ModAPIHostSubsystem.h"
#include "ModTestActor.h"
#include "UnitTests.modviews.h"
#include "UnitTests.modabi.h"
#include "UnitTests.moderrors.h"
namespace Mod::Tests
{
using FFixtureTraits = API::TBindingTraits<AModTestActor>;

struct FActorFixture
{
	FTestWorld World{true};
	UModAPIHostSubsystem* Host = nullptr;
	AModTestActor* Actor = nullptr;
	API::FScope Scope;
	API::FRegistration Provider;
	API::FCaller Caller;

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

	auto View()
	{
		return API::BindView<AModTestActor>(*Host->GetRegistry(), Caller);
	}
};

struct FNativeActor
{
	API::FWorldCaller Caller;
	UMF_UnitTests_Common_FHostAPIV1 Table{};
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
		                                 &Table) == MOD_ERROR_NONE);
	}
};
} // namespace Mod::Tests
