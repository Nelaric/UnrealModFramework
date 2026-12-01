// Copyright (c) 2026 Nelaric Contributors
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "ModAPIHostSubsystem.h"
#include "ModTestRegistry.h"
#include "ModTestSave.h"

namespace Mod::Tests
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFunctionalWorldPreparationTest,
                                 "Nelaric.TestSuite.Runtime.FunctionalTests.Editor.Lifecycle.WorldPreparation",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFunctionalWorldPreparationTest::RunTest(const FString&)
{
	FTestWorld World(true);
	bool bPrepared = false;
	Extension::FWorldPolicy Policy;
	Policy.ValidatePreparation = [&](FString&)
	{
		bPrepared = true;
		return !World.Get().GetSubsystem<UModExtensionSubsystem>()->IsReady();
	};
	auto* Extensions = ReadyExtensions(*this, World, MoveTemp(Policy));
	return TestTrue(TEXT("Validate preparation before publishing the plan"), Extensions && bPrepared);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFunctionalWorldNotReadyTest,
                                 "Nelaric.TestSuite.Runtime.FunctionalTests.Editor.Lifecycle.WorldNotReady",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFunctionalWorldNotReadyTest::RunTest(const FString&)
{
	FTestWorld World(true);
	auto* Extensions = World.Get().GetSubsystem<UModExtensionSubsystem>();
	if (!TestNotNull(TEXT("Unprepared World extension subsystem"), Extensions))
	{
		return false;
	}
	TestFalse(TEXT("Gameplay gate initially closed"), Extensions->IsReady());
	TestTrue(TEXT("No gameplay digest before preparation"), Extensions->GetGameplayDigest().IsEmpty());
	FString Error;
	auto Snapshot = SaveSnapshot();
	TestFalse(TEXT("Save cannot capture an unprepared World"),
	          Extension::FModExtensionSave::Capture(*Extensions, SavePolicy(Snapshot), Snapshot, Error));
	return TestEqual(TEXT("Unprepared World diagnostic"), Error,
	                 FString(TEXT("The World is not ready to capture save metadata.")));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFunctionalWorldShutdownTest,
                                 "Nelaric.TestSuite.Runtime.FunctionalTests.Editor.Lifecycle.WorldShutdown",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFunctionalWorldShutdownTest::RunTest(const FString&)
{
	FTestWorld World(true);
	auto* Extensions = ReadyExtensions(*this, World);
	if (!Extensions)
	{
		return false;
	}
	auto* Host = World.GetGameInstance()->GetSubsystem<UModAPIHostSubsystem>();
	if (!TestNotNull(TEXT("Host API subsystem"), Host))
	{
		return false;
	}
	API::FScope Scope;
	API::FCaller Caller;
	API::FNativeContext Native;
	if (!Take(*this, TEXT("Open World scope"), Host->FindOrOpenWorldScope(&World.Get()), Scope) ||
	    !Take(*this, TEXT("Open World caller"), Host->GetRegistry()->CreateCaller(Scope, {}), Caller) ||
	    !Take(*this, TEXT("Open World native context"), API::FNativeAccess::Open(*Host->GetRegistry(), Caller), Native))
	{
		return false;
	}
	World.Close();
	return ExpectError(*this, TEXT("World shutdown revokes previous native context"),
	                   API::FNativeAccess::Close(Native.Context), API::EError::BindingExpired);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFunctionalWorldIsolationTest,
                                 "Nelaric.TestSuite.Runtime.FunctionalTests.Editor.Lifecycle.WorldIsolation",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFunctionalWorldIsolationTest::RunTest(const FString&)
{
	FTestRegistry First;
	FTestRegistry Second;
	if (!First.Open(*this) || !Second.Open(*this))
	{
		return false;
	}
	TestNotEqual(TEXT("Separate providers"), First.Object.Get(), Second.Object.Get());
	ExpectError(*this, TEXT("First registry rejects second World's caller"),
	            First.Registry.BindProvider(First.TypeId(), First.Signature, Second.Caller),
	            API::EError::BindingExpired);
	ExpectError(*this, TEXT("Close first World scope"), First.Registry.CloseScope(First.Scope), API::EError::None);
	ExpectError(*this, TEXT("First binding expires"), First.Enter(First.Binding), API::EError::BindingExpired);
	return ExpectError(*this, TEXT("Second World still admits calls"), Second.Enter(Second.Binding), API::EError::None);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFunctionalGameplayDigestTest,
                                 "Nelaric.TestSuite.Runtime.FunctionalTests.Editor.Lifecycle.GameplayDigest",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFunctionalGameplayDigestTest::RunTest(const FString&)
{
	FTestWorld World(true);
	auto* Extensions = ReadyExtensions(*this, World);
	if (!Extensions)
	{
		return false;
	}
	const FString Digest = Extensions->GetGameplayDigest();
	TestEqual(TEXT("Published digest is SHA-256"), Digest.Len(), 64);
	TestTrue(TEXT("Matches the exact published plan"), Extensions->MatchesGameplayDigest(Digest));
	FString Different = Digest;
	Different[0] = Digest[0] == TEXT('0') ? TEXT('1') : TEXT('0');
	TestFalse(TEXT("Reject another plan digest"), Extensions->MatchesGameplayDigest(Different));
	Extensions->Stop();
	return TestFalse(TEXT("A stopped World can no longer acknowledge its prior digest"),
	                 Extensions->MatchesGameplayDigest(Digest));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFunctionalSessionTerminationTest,
                                 "Nelaric.TestSuite.Runtime.FunctionalTests.Editor.Lifecycle.SessionTermination",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFunctionalSessionTerminationTest::RunTest(const FString&)
{
	FTestWorld World(true);
	auto* Extensions = ReadyExtensions(*this, World);
	if (!Extensions)
	{
		return false;
	}
	auto* Host = World.GetGameInstance()->GetSubsystem<UModAPIHostSubsystem>();
	if (!TestNotNull(TEXT("Host API subsystem"), Host))
	{
		return false;
	}
	TestFalse(TEXT("An active World prevents ending its extension session"), Host->EndExtensionSession());
	TestTrue(TEXT("Rejected termination leaves the World ready"), Extensions->IsReady());
	Extensions->Stop();
	TestTrue(TEXT("End session after the World drains"), Host->EndExtensionSession());
	return TestFalse(TEXT("Closed World remains closed"), Extensions->IsReady());
}

} // namespace Mod::Tests

#endif
