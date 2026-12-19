// Copyright (c) 2026 Nelaric Contributors
#if !WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS && !MOD_API_BOOTSTRAP && __has_include("ModTestActor.h")

#include "Engine/World.h"
#include "HAL/PlatformMisc.h"
#include "Misc/AutomationTest.h"
#include "ModExtensionSubsystem.h"
#include "ModTestActor.h"
#include "ModTestWorld.h"

namespace Mod::Tests
{
namespace
{
const FName ChangeId(TEXT("hook/ue.common.modtestactor/change-value"));

bool MountFixture(FAutomationTestBase& Test, const FString& ModId, const TSet<FName>& Grants)
{
	Loader::FLoadPolicy Policy;
	Policy.Grants.Add(ModId, Grants);
	const auto Loaded = Loader::IModLoaderModule::Get().LoadPackage(
	    FPlatformMisc::GetEnvironmentVariable(TEXT("UMF_TEST_MOD_ARCHIVE")), Policy);
	const auto HasWasmFile = [&](const TCHAR* Path)
	{
		return Loaded.Package.ProgramFiles.ContainsByPredicate(
		    [Path](const Loader::FModProgramFile& File)
		    {
			    return File.ExecutorId.Equals(TEXT("Wasm"), ESearchCase::CaseSensitive) &&
			           File.Path.Equals(Path, ESearchCase::CaseSensitive) && !File.Bytes.IsEmpty();
		    });
	};
	return Test.TestTrue(*FString::Printf(TEXT("Mount %s (%s)"), *ModId, *Loaded.Detail), Loaded.IsSuccess()) &&
	       Test.TestEqual(TEXT("Mounted fixture identity"), Loaded.Package.ModId, ModId) &&
	       Test.TestEqual(TEXT("Mounted fixture digest"), Loaded.Package.ArchiveSha256,
	                      FPlatformMisc::GetEnvironmentVariable(TEXT("UMF_TEST_MOD_SHA256"))) &&
	       Test.TestTrue(TEXT("Mounted package contains the WASM module"), HasWasmFile(TEXT("Main.wasm"))) &&
	       Test.TestTrue(TEXT("Mounted package contains the WASM descriptor"), HasWasmFile(TEXT("Program.json"))) &&
	       Test.TestTrue(TEXT("Mounted package declares a WASM implementation"),
	                     Loaded.Package.Implementations.ContainsByPredicate(
	                         [](const Loader::FModImplementation& Implementation)
	                         {
		                         return Implementation.ExecutorId.Equals(TEXT("Wasm"), ESearchCase::CaseSensitive) &&
		                                !Implementation.Entry.IsEmpty();
	                         }));
}

Extension::FWorldPolicy SelectFixture(const FString& ModId, const TSet<FName>& Grants)
{
	Extension::FWorldPolicy Policy;
	Policy.Selection.Enabled = TSet<FString>{ModId};
	Policy.Selection.Required.Add(ModId);
	Policy.Grants.Add(ModId, Grants);
	return Policy;
}

AModTestActor* StartFixture(FAutomationTestBase& Test, FTestWorld& World, const FString& ModId,
                            const TSet<FName>& Grants)
{
	auto* Subsystem = World.Get().GetSubsystem<UModExtensionSubsystem>();
	if (!Test.TestNotNull(TEXT("World owns its extension subsystem"), Subsystem))
	{
		return nullptr;
	}
	FString Error;
	const bool bReady = Subsystem->Prepare(SelectFixture(ModId, Grants), Error);
	if (!Test.TestTrue(*FString::Printf(TEXT("Prepare %s (%s)"), *ModId, *Error), bReady))
	{
		return nullptr;
	}
	auto* Actor = World.Get().SpawnActor<AModTestActor>();
	if (Test.TestNotNull(TEXT("Spawn an exported Actor"), Actor))
	{
		Actor->DispatchBeginPlay();
	}
	return Actor;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FModAPreInputTest, "Nelaric.TestSuite.Packaged.FunctionalTests.Game.Hook.ModAPreInput",
                                 EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FModAPreInputTest::RunTest(const FString&)
{
	const FString Id(TEXT("moda"));
	const TSet<FName> Grants{ChangeId, FName(TEXT("hook/ue.common.modtestactor/change-value.ModifyInputs"))};
	if (!MountFixture(*this, Id, Grants))
	{
		return false;
	}
	FTestWorld World(true);
	auto* Actor = StartFixture(*this, World, Id, Grants);
	if (!Actor)
	{
		return false;
	}
	TestEqual(TEXT("Actor starts at 100"), Actor->GetValue(), 100);
	TestEqual(TEXT("ModA changes the delta from 10 to 20"), Actor->ChangeValue(10), 120);
	TestEqual(TEXT("The core committed the modified value"), Actor->GetValue(), 120);
	return TestEqual(TEXT("The core ran once"), Actor->GetChangeCalls(), 1);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FModBWorldEventsTest,
                                 "Nelaric.TestSuite.Packaged.FunctionalTests.Game.Event.ModBWorldEvents",
                                 EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FModBWorldEventsTest::RunTest(const FString&)
{
	const FString Id(TEXT("modb"));
	if (!MountFixture(*this, Id, {}))
	{
		return false;
	}
	FTestWorld First(true);
	FTestWorld Second(true);
	auto* A = StartFixture(*this, First, Id, {});
	auto* B = StartFixture(*this, Second, Id, {});
	if (!A || !B)
	{
		return false;
	}
	const FName EventId(TEXT("event/ue.common.modtestactor/value-changed"));
	Extension::FEndpoint Endpoint;
	TestTrue(TEXT("Publish through the first World's endpoint"),
	         UModExtensionSubsystem::EmitScalar(*A, EventId, Endpoint, int32{11}) == API::EError::None);
	B->ValueChanged(22);
	A->ValueChanged(33);
	First.Get().GetSubsystem<UModExtensionSubsystem>()->Stop();
	TestTrue(TEXT("A retained endpoint cannot publish after its subscriptions close"),
	         UModExtensionSubsystem::EmitScalar(*A, EventId, Endpoint, int32{55}) == API::EError::NotReady);
	First.Close();
	B->ValueChanged(44);
	Second.Close();
	// The Python case checks the records emitted by the native subscriber, including both close callbacks.
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FModCPostCommitTest,
                                 "Nelaric.TestSuite.Packaged.FunctionalTests.Game.Hook.ModCPostCommit",
                                 EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FModCPostCommitTest::RunTest(const FString&)
{
	const FString Id(TEXT("modc"));
	const TSet<FName> Grants{ChangeId};
	if (!MountFixture(*this, Id, Grants))
	{
		return false;
	}
	{
		FTestWorld Denied(true);
		auto* Extensions = Denied.Get().GetSubsystem<UModExtensionSubsystem>();
		if (!TestNotNull(TEXT("World owns its extension subsystem"), Extensions))
		{
			return false;
		}
		FString Error;
		AddExpectedError(TEXT("modc"), EAutomationExpectedErrorFlags::Contains, 1);
		TestFalse(TEXT("Cannot register ModC without the Hook grant"),
		          Extensions->Prepare(SelectFixture(Id, {}), Error));
		TestFalse(TEXT("A rejected World stays closed"), Extensions->IsReady());
	}
	FTestWorld Allowed(true);
	auto* Actor = StartFixture(*this, Allowed, Id, Grants);
	if (!Actor)
	{
		return false;
	}
	TestEqual(TEXT("Generated Hook returns its committed value after Post fails"), Actor->ChangeValue(8), 108);
	TestEqual(TEXT("Generated Hook keeps the Actor change"), Actor->GetValue(), 108);
	TestEqual(TEXT("The generated Hook ran the core once"), Actor->GetChangeCalls(), 1);
	Extension::FEndpoint Endpoint;
	int32 Calls = 0;
	const auto Result = UModExtensionSubsystem::InvokeScalar<int32>(
	    *Actor, ChangeId, Endpoint, 3,
	    [&](int32 Value) -> Extension::TCoreResult<int32>
	    {
		    ++Calls;
		    return {Actor->UnobservedChange(Value), API::EError::None, true};
	    },
	    [](int32) { return true; }, [](int32) { return true; });
	TestTrue(TEXT("Post failure reaches the caller"), Result.Error == API::EError::CallbackFailed);
	TestTrue(TEXT("Post failure preserves the commit flag"), Result.bCommitted);
	TestEqual(TEXT("The dispatch reports the committed result"), Result.Value, 111);
	TestEqual(TEXT("The error did not replay the core"), Calls, 1);
	return TestEqual(TEXT("The error did not roll back the Actor"), Actor->GetValue(), 111);
}
} // namespace Mod::Tests

#endif
