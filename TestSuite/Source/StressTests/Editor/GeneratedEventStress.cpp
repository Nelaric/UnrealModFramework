// Copyright (c) 2026 Nelaric Contributors
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS && !MOD_API_BOOTSTRAP &&                                                  \
    __has_include("ModTestActor.h") && __has_include("UnitTests.modviews.h")

#include "Misc/AutomationTest.h"
#include "ModTestActor.h"
#include "ModTestSave.h"

namespace Mod::Tests
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStressEventQueueCapacityTest,
                                 "Nelaric.TestSuite.Host.StressTests.Editor.Event.EventQueueCapacity",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FStressEventQueueCapacityTest::RunTest(const FString&)
{
	FTestWorld World(true);
	auto* Extensions = ReadyExtensions(*this, World);
	auto* Actor = World.Get().SpawnActor<AModTestActor>();
	if (!Extensions || !TestNotNull(TEXT("Spawn the real exported Actor"), Actor))
	{
		return false;
	}
	Actor->DispatchBeginPlay();
	constexpr int32 DocumentedCapacity = 256;
	Extension::FEndpoint Endpoint;
	const FName EventId(TEXT("event/ue.common.modtestactor/value-queued"));
	const auto Publish = [&](int32 Value)
	{ return static_cast<uint8>(UModExtensionSubsystem::EmitScalar(*Actor, EventId, Endpoint, Value)); };
	for (int32 Index = 0; Index < DocumentedCapacity; ++Index)
	{
		if (!TestEqual(TEXT("Queue accepts every item up to its documented capacity"), Publish(Index),
		               static_cast<uint8>(API::EError::None)))
		{
			return false;
		}
	}
	TestEqual(TEXT("The next item is rejected"), Publish(DocumentedCapacity),
	          static_cast<uint8>(API::EError::QueueFull));
	World.Tick();
	TestEqual(TEXT("An actual World tick drains the queue"), Publish(57), static_cast<uint8>(API::EError::None));
	Extensions->Stop();
	const uint8 Closed = Publish(90);
	return TestEqual(TEXT("Stopped World rejects new delivery"), Closed, static_cast<uint8>(API::EError::NotReady));
}

} // namespace Mod::Tests

#endif
