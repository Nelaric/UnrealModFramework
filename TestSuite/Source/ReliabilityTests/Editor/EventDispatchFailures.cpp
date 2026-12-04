// Copyright (c) 2026 Nelaric Contributors
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS && !MOD_API_BOOTSTRAP && __has_include("ModTestActor.h")
#include "../../Infrastructure/Fixtures/Dispatch.h"
#include "ModAPIHost.h"

namespace Mod::Tests
{
IMPLEMENT_COMPLEX_AUTOMATION_TEST(FReliabilityTestsEventHostCases,
                                  "Nelaric.TestSuite.Host.ReliabilityTests.Editor.Event",
                                  EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
void FReliabilityTestsEventHostCases::GetTests(TArray<FString>& Names, TArray<FString>& Commands) const
{
	for (const TCHAR* Name : {TEXT("EventDuplicateSubscription"), TEXT("EventSubscriptionConflict"),
	                          TEXT("EventExpiredSubscriber"), TEXT("EventStaleToken"), TEXT("EventRecursivePublish"),
	                          TEXT("EventQueueOverflow"), TEXT("EventExpiredPayload"), TEXT("EventWorldShutdown"),
	                          TEXT("EventCallbackFailure"), TEXT("EventMutationDuringPublish")})
	{
		Names.Add(Name);
		Commands.Add(Name);
	}
}
bool FReliabilityTestsEventHostCases::RunTest(const FString& Case)
{

	FDispatch F;
	if (!F.Open(*this))
		return false;
	TArray<int32> Seen;
	auto Record = [&](int32 V)
	{
		Seen.Add(V);
		return EErr::None;
	};
	if (Case == TEXT("EventDuplicateSubscription") || Case == TEXT("EventSubscriptionConflict"))
	{
		auto Identity = MakeShared<int32>(3);
		FSub First;
		if (!Take(*this, TEXT("Initial listener"),
		          F.Listen(*F.A, ActorEvent, TEXT("same"), Record, {}, nullptr, Identity), First))
			return false;
		auto Same = F.Listen(*F.A, ActorEvent, TEXT("same"), Record, {}, nullptr, Identity);
		if (!TestTrue(TEXT("Same listener identity is idempotent"),
		              Same.IsSuccess() && Same.GetValue().Serial == First.Serial))
			return false;
		ExpectError(*this, TEXT("Same key with different identity rejected"),
		            F.Listen(*F.A, ActorEvent, TEXT("same"), Record, {}, nullptr, MakeShared<int32>(4)),
		            EErr::InvalidArgument);
		F.Emit(ActorEvent, 4);
		return TestTrue(TEXT("Single delivery remains"), Seen == TArray<int32>{4});
	}
	if (Case == TEXT("EventStaleToken"))
	{
		FSub Old, Fresh;
		if (!Take(*this, TEXT("First listener"), F.Listen(*F.A, ActorEvent, TEXT("x"), Record), Old))
			return false;
		F.Bus->Unregister(*F.A, Old);
		if (!Take(*this, TEXT("Replacement listener"), F.Listen(*F.A, ActorEvent, TEXT("x"), Record), Fresh))
			return false;
		F.Bus->Unregister(*F.A, Old);
		F.Bus->Unregister(*F.B, Fresh);
		F.Emit(ActorEvent, 8);
		return TestTrue(TEXT("Old or foreign token cannot remove replacement"),
		                Fresh.Serial != Old.Serial && Seen == TArray<int32>{8});
	}
	if (Case == TEXT("EventExpiredSubscriber"))
	{
		auto* Target = F.World.Get().SpawnActor<AActor>();
		if (!TestNotNull(TEXT("Transient subscriber"), Target))
			return false;
		Target->DispatchBeginPlay();
		if (!F.Listen(*F.A, ActorEvent, TEXT("target"), Record, {}, Target).IsSuccess())
			return false;
		F.Emit(ActorEvent, 1);
		if (!TestTrue(TEXT("Destroy transient subscriber"), Target->Destroy()))
			return false;
		F.Emit(ActorEvent, 2);
		return TestTrue(TEXT("Destroyed listener excluded"), Seen == TArray<int32>{1});
	}
	if (Case == TEXT("EventExpiredPayload"))
	{
		auto* Object = F.World.Get().SpawnActor<AModTestActor>();
		if (!TestNotNull(TEXT("Queued payload Actor"), Object))
			return false;
		if (!F.Listen<Extension::FPayload>(*F.A, QueuedObjectEvent, TEXT("object"),
		                                   [&](Extension::FPayload P)
		                                   {
			                                   Seen.Add(P.GetObject() == F.Actor ? 1 : 2);
			                                   return EErr::None;
		                                   })
		         .IsSuccess())
			return false;
		F.Emit(QueuedObjectEvent, Extension::FPayload::FromObject(Object));
		Object->Destroy();
		F.Emit(QueuedObjectEvent, Extension::FPayload::FromObject(F.Actor));
		F.World.Tick();
		return TestTrue(TEXT("Expired message discarded, subsequent live message delivered"), Seen == TArray<int32>{1});
	}
	if (Case == TEXT("EventRecursivePublish"))
	{
		EErr Nested = EErr::None;
		bool Inside = false;
		if (!F.Listen(*F.A, ActorEvent, TEXT("recursive"),
		              [&](int32 V)
		              {
			              Seen.Add(V);
			              if (!Inside)
			              {
				              TGuardValue<bool> Guard(Inside, true);
				              Nested = F.Emit(ActorEvent, V + 1);
			              }
			              return EErr::None;
		              })
		         .IsSuccess())
			return false;
		F.Emit(ActorEvent, 1);
		F.Emit(ActorEvent, 7);
		return TestTrue(TEXT("Recursive deliveries rejected, gate reopens"),
		                Nested == EErr::ReentrantCall && Seen == TArray<int32>{1, 7});
	}
	if (Case == TEXT("EventQueueOverflow") || Case == TEXT("EventWorldShutdown"))
	{
		if (!F.Listen(*F.A, QueuedEvent, TEXT("queue"), Record).IsSuccess())
			return false;
		if (Case == TEXT("EventWorldShutdown"))
		{
			F.Emit(QueuedEvent, 1);
			F.Bus->Stop();
			F.World.Tick();
			return TestTrue(TEXT("Stopped World discards pending work"),
			                Seen.IsEmpty() && F.Emit(QueuedEvent, 2) == EErr::NotReady);
		}
		for (int32 I = 0; I < 256; ++I)
			if (F.Emit(QueuedEvent, I) != EErr::None)
			{
				AddError(TEXT("Queue closed before its specified capacity"));
				return false;
			}
		TestTrue(TEXT("257th message refused"), F.Emit(QueuedEvent, -1) == EErr::QueueFull);
		for (int I = 0; I < 4; ++I)
			F.World.Tick();
		TestEqual(TEXT("All admitted values dispatched"), Seen.Num(), 256);
		for (int32 I = 0; I < Seen.Num(); ++I)
			if (Seen[I] != I)
			{
				AddError(TEXT("Queue loss or reordering"));
				return false;
			}
		F.Emit(QueuedEvent, 999);
		F.World.Tick();
		return TestTrue(TEXT("Capacity recovered"), Seen.Last() == 999);
	}
	if (Case == TEXT("EventCallbackFailure"))
	{
		if (!F.Listen(*F.A, ActorEvent, TEXT("fails"), [](int32) { return EErr::CallbackFailed; }).IsSuccess() ||
		    !F.Listen(*F.B, ActorEvent, TEXT("continues"), Record).IsSuccess())
			return false;
		F.Emit(ActorEvent, 2);
		F.Emit(ActorEvent, 3);
		return TestTrue(TEXT("Observer failure cannot suppress another listener or later publication"),
		                Seen == TArray<int32>{2, 3});
	}
	bool Added = false;
	if (!F.Listen(*F.A, ActorEvent, TEXT("first"),
	              [&](int32 V)
	              {
		              Seen.Add(V);
		              if (!Added)
		              {
			              Added =
			                  F.Listen(*F.B, ActorEvent, TEXT("late"), [&](int32 X) { return Record(-X); }).IsSuccess();
		              }
		              return EErr::None;
	              })
	         .IsSuccess())
		return false;
	F.Emit(ActorEvent, 3);
	F.Emit(ActorEvent, 4);
	return TestTrue(TEXT("New registration starts with the next publication"),
	                Added && Seen == TArray<int32>{3, 4, -4});
}
} // namespace Mod::Tests
#endif
