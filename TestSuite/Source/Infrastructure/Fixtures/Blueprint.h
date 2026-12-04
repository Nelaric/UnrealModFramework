// Copyright (c) 2026 Nelaric Contributors
#pragma once
#include "Dispatch.h"
#include "ModAPIHostSubsystem.h"
#include "ModTestBlueprintBase.h"
#include "HAL/PlatformMisc.h"
#include "UnitTests.modabi.h"
#include "UnitTests.moderrors.h"
namespace Mod::Tests
{
struct FBlueprintFixture
{
	FDispatch F;
	UModAPIHostSubsystem* Host = nullptr;
	AModTestBlueprintBase* Object = nullptr;
	API::FRegistration BP, Native;
	API::FWorldCaller Caller;
	UMF_UnitTests_ModAPI_FHostAPIV1 Table{};
	FString Signature;
	bool Open(FAutomationTestBase& T, bool Child = false)
	{
		F.World.Get().InitializeActorsForPlay(FURL());
		if (!F.Open(T))
			return false;
		auto* Class = LoadClass<AModTestBlueprintBase>(
		    nullptr, Child ? TEXT("/Game/UMFTests/BP_ContractChild.BP_ContractChild_C")
		                   : TEXT("/Game/UMFTests/BP_ContractProbe.BP_ContractProbe_C"));
		if (!T.TestNotNull(TEXT("Reload compiled asset class"), Class))
			return false;
		Object = F.World.Get().SpawnActor<AModTestBlueprintBase>(Class);
		if (!Object)
			return false;
		Object->DispatchBeginPlay();
		Host = F.World.GetGameInstance()->GetSubsystem<UModAPIHostSubsystem>();
		Signature = FPlatformMisc::GetEnvironmentVariable(TEXT("UMF_TEST_BP_SIGNATURE"));
		if (!Host || !T.TestEqual(TEXT("Generated Blueprint table signature length"), Signature.Len(), 64))
			return false;
		auto Query = reinterpret_cast<decltype(&UMF_UnitTests_ModAPI_GetHostAPIV1)>(
		    API::FNativeAccess::FindHostQuery(TEXT("ModAPI"), TEXT("UMF_UnitTests_ModAPI_GetHostAPIV1")));
		return T.TestTrue(TEXT("Published native handle to Blueprint provider"),
		                  Query && Query(UE_UMF_UNITTESTS_ABI_VERSION, sizeof(Table), UE_UMF_UNITTESTS_ABI_HASH,
		                                 &Table) == MOD_ERROR_NONE) &&
		       Take(T, TEXT("Native actor provider"), Host->RegisterWorldProvider(FActorType::TypeId(), F.Actor),
		            Native) &&
		       Take(T, TEXT("Blueprint actor provider"),
		            Host->RegisterWorldProvider(TEXT("testsuite.blueprint.probe"), Object), BP) &&
		       Take(T, TEXT("Open caller with generated signature"),
		            Host->OpenWorldCaller(&F.World.Get(), TEXT("testsuite.blueprint.probe"), *Signature,
		                                  {TEXT("TestWrite")}),
		            Caller);
	}
};
} // namespace Mod::Tests
