// Copyright (c) 2026 Nelaric Contributors
/** @file Blueprint.h
 * @brief Provides Blueprint fixtures for extension and API tests.
 * @details Part of the TestSuite integration infrastructure.
 */
#pragma once
#include "Dispatch.h"
#include "ModAPIHostSubsystem.h"
#include "ModTestBlueprintBase.h"
#include "HAL/PlatformMisc.h"
#include "UnitTests.modabi.h"
namespace Mod::Tests
{
/// Provides blueprint fixture support for native integration cases.
struct FBlueprintFixture
{
	/// Records the f selected for the blueprint fixture.
	FDispatch F;
	/// Address of the host accessed through the blueprint fixture.
	UModAPIHostSubsystem* Host = nullptr;
	/// Address of the object accessed through the blueprint fixture.
	AModTestBlueprintBase* Object = nullptr;
	/// Records the bp selected for the blueprint fixture.
	API::FRegistration BP, Native;
	/// Records the caller selected for the blueprint fixture.
	API::FWorldCaller Caller;
	/// Records the table selected for the blueprint fixture.
	UMF_UnitTests_ModAPI_FHostAPIV1 Table{};
	/// Generated signature used to check contract compatibility.
	FString Signature;
	/** @brief Opens the child used by the blueprint fixture.
	 * @param T Automation test base supplied to the blueprint fixture.
	 * @param Child Whether to apply the child behavior.
	 * @return Whether the blueprint fixture accepted the requested operation.
	 */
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
		                                 &Table) == 0u) &&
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
