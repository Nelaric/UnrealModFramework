// Copyright (c) 2026 Nelaric Contributors
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS && !MOD_API_BOOTSTRAP &&                                                  \
    __has_include("ModTestActor.h") && __has_include("UnitTests.modviews.h")

#include "Misc/AutomationTest.h"
#include "ModTestActor.h"
#include "ModTestRegistry.h"
#include "ModTestSave.h"

namespace Mod::Tests
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFunctionalHookWithoutHandlerTest,
                                 "Nelaric.TestSuite.Host.FunctionalTests.Editor.Hook.HookWithoutHandler",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFunctionalHookWithoutHandlerTest::RunTest(const FString&)
{
	FTestWorld World(true);
	auto* Extensions = ReadyExtensions(*this, World);
	auto* Actor = World.Get().SpawnActor<AModTestActor>();
	if (!Extensions || !TestNotNull(TEXT("Spawn the real exported Actor"), Actor))
	{
		return false;
	}
	Actor->DispatchBeginPlay();
	TArray<Extension::FDefinition> Definitions;
	Extension::FGeneratedRegistration::DescribeAll(Definitions);
	if (!TestTrue(TEXT("Generated Hook is registered"),
	              Definitions.ContainsByPredicate(
	                  [](const auto& Entry)
	                  { return Entry.Id == FName(TEXT("hook/ue.common.modtestactor/change-value")); })))
	{
		return false;
	}
	TestEqual(TEXT("Original core's result"), Actor->ChangeValue(10), 110);
	TestEqual(TEXT("Original core commits actual Actor state"), Actor->GetValue(), 110);
	return TestEqual(TEXT("Original core executed once"), Actor->GetChangeCalls(), 1);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFunctionalHookOriginalBodyTest,
                                 "Nelaric.TestSuite.Host.FunctionalTests.Editor.Hook.HookOriginalBody",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFunctionalHookOriginalBodyTest::RunTest(const FString&)
{
	FTestWorld World(true);
	auto* Extensions = ReadyExtensions(*this, World);
	auto* Actor = World.Get().SpawnActor<AModTestActor>();
	if (!Extensions || !TestNotNull(TEXT("Spawn the real exported Actor"), Actor))
	{
		return false;
	}
	Actor->DispatchBeginPlay();
	for (int32 Index = 0; Index < 3; ++Index)
	{
		TestEqual(TEXT("Core result after invocation"), Actor->ChangeValue(7), 100 + 7 * (Index + 1));
		TestEqual(TEXT("Original body commits exactly once per synchronous call"), Actor->GetChangeCalls(), Index + 1);
	}
	return TestEqual(TEXT("Final game state"), Actor->GetValue(), 121);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFunctionalEventWithoutSubscriberTest,
                                 "Nelaric.TestSuite.Host.FunctionalTests.Editor.Event.EventWithoutSubscriber",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFunctionalEventWithoutSubscriberTest::RunTest(const FString&)
{
	FTestWorld World(true);
	auto* Extensions = ReadyExtensions(*this, World);
	auto* Actor = World.Get().SpawnActor<AModTestActor>();
	if (!Extensions || !TestNotNull(TEXT("Spawn the real exported Actor"), Actor))
	{
		return false;
	}
	Actor->DispatchBeginPlay();
	Extension::FEndpoint Endpoint;
	const FName EventId(TEXT("event/ue.common.modtestactor/value-changed"));
	const auto Result = UModExtensionSubsystem::EmitScalar(*Actor, EventId, Endpoint, int32{42});
	TestEqual(TEXT("Actual empty dispatch"), static_cast<uint8>(Result), static_cast<uint8>(API::EError::None));
	Actor->ValueChanged(42);
	return TestEqual(TEXT("Publishing a fact does not change the Actor's business state"), Actor->GetValue(), 100);
}

} // namespace Mod::Tests

#endif
