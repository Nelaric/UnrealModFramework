// Copyright (c) 2026 Nelaric Contributors
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS && !MOD_API_BOOTSTRAP && __has_include("ModTestActor.h")
#include "../../Infrastructure/Fixtures/Dispatch.h"
#include "ModAPIHost.h"

namespace Mod::Tests
{
IMPLEMENT_COMPLEX_AUTOMATION_TEST(FFunctionalTestsEventHostCases, "Nelaric.TestSuite.Host.FunctionalTests.Editor.Event",
                                  EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
void FFunctionalTestsEventHostCases::GetTests(TArray<FString>& Names, TArray<FString>& Commands) const
{
	for (const TCHAR* Name :
	     {TEXT("EventSubscribe"), TEXT("EventPublish"), TEXT("EventUnsubscribe"), TEXT("EventMultipleSubscribers"),
	      TEXT("EventImmediate"), TEXT("EventNextTick"), TEXT("EventPriority"), TEXT("EventOrdering"),
	      TEXT("EventScalarPayload"), TEXT("EventStructPayload"), TEXT("EventObjectPayload"),
	      TEXT("EventReadOnlyPayload"), TEXT("EventPublishPermission"), TEXT("EventSubscribePermission"),
	      TEXT("EventImmediateUnsubscribe"), TEXT("EventSnapshot")})
	{
		Names.Add(Name);
		Commands.Add(Name);
	}
}
bool FFunctionalTestsEventHostCases::RunTest(const FString& Case)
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
	auto Ok = [&](const auto& R) { return ExpectError(*this, TEXT("Register event listener"), R, EErr::None); };
	if (Case == TEXT("EventStructPayload"))
	{
		FModTestPayload Original;
		Original.Count = 27;
		Original.Amount = 3.25;
		double Amount = 0;
		if (!Ok(F.Listen<Extension::FPayload>(*F.A, StructEvent, TEXT("data"),
		                                      [&](Extension::FPayload P)
		                                      {
			                                      const auto* S = P.GetStruct().GetPtr<FModTestPayload>();
			                                      if (!S)
				                                      return EErr::SignatureMismatch;
			                                      Seen.Add(S->Count);
			                                      Amount = S->Amount;
			                                      return EErr::None;
		                                      })))
			return false;
		auto P = Extension::FPayload::FromStruct(Original);
		Original.Count = -5;
		Original.Amount = 12;
		TestTrue(TEXT("Dispatch projected structure"), F.Emit(StructEvent, P) == EErr::None);
		return TestTrue(TEXT("Listener observed an owned copy"), Seen == TArray<int32>{27} && Amount == 3.25);
	}
	if (Case == TEXT("EventObjectPayload") || Case == TEXT("EventReadOnlyPayload"))
	{
		API::FObjectBinding Retained;
		bool Saw = false, ReadOnly = false;
		if (!Ok(F.Listen<Extension::FPayload>(*F.A, ObjectEvent, TEXT("object"),
		                                      [&](Extension::FPayload P)
		                                      {
			                                      auto V = P.GetObjectView();
			                                      if (!V.IsSuccess())
				                                      return V.GetError();
			                                      Retained = V.GetValue();
			                                      auto Read = API::FHostAccess::Enter(Retained, FActorType::TypeId(),
			                                                                          API::EScope::World, {}, false);
			                                      Saw = Read.IsSuccess() && Read.GetValue() == F.Actor;
			                                      ReadOnly = API::FHostAccess::Enter(Retained, FActorType::TypeId(),
			                                                                         API::EScope::World, {}, true)
			                                                     .GetError() == EErr::ReadOnly;
			                                      return EErr::None;
		                                      })))
			return false;
		TestTrue(TEXT("Emit borrowed object"),
		         F.Emit(ObjectEvent, Extension::FPayload::FromObject(F.Actor)) == EErr::None);
		TestTrue(TEXT("Observer can read the exact object and cannot write"), Saw && ReadOnly);
		return ExpectError(*this, TEXT("Borrow expires when callback returns"),
		                   Retained.ResolveCalls(FActorType::TypeId(), FActorType::Signature), EErr::BindingExpired);
	}
	if (Case == TEXT("EventPublishPermission") || Case == TEXT("EventSubscribePermission"))
	{
		ExpectError(*this, TEXT("Subscriber without grant"), F.Listen(*F.Denied, SecuredEvent, TEXT("deny"), Record),
		            EErr::PermissionDenied);
		if (!Ok(F.Listen(*F.A, SecuredEvent, TEXT("allow"), Record)))
			return false;
		TestTrue(TEXT("Unprivileged publisher refused"), F.Emit(SecuredEvent, 7, F.Denied) == EErr::PermissionDenied);
		TestTrue(TEXT("Privileged publisher accepted"), F.Emit(SecuredEvent, 19, F.B) == EErr::None);
		return TestTrue(TEXT("Only authorized payload delivered"), Seen == TArray<int32>{19});
	}
	if (Case == TEXT("EventPriority") || Case == TEXT("EventOrdering") || Case == TEXT("EventMultipleSubscribers"))
	{
		const bool Edge = Case == TEXT("EventOrdering");
		Extension::FOrder A, B;
		A.Priority = 20;
		B.Priority = 0;
		if (Edge)
			A.Before.Add(TEXT("b"));
		if (!Ok(F.Listen(
		        *F.B, ActorEvent, TEXT("b"), [&](int32 V) { return Record(-V); }, B)) ||
		    !Ok(F.Listen(*F.A, ActorEvent, TEXT("a"), Record, A)))
			return false;
		F.Actor->ValueChanged(9);
		if (Case == TEXT("EventMultipleSubscribers"))
			return TestTrue(TEXT("Both independent recipients see one payload"),
			                Seen.Num() == 2 && Seen.Contains(9) && Seen.Contains(-9));
		return TestTrue(TEXT("Explicit priority and order constraints"),
		                Seen == (Edge ? TArray<int32>{9, -9} : TArray<int32>{-9, 9}));
	}
	if (Case == TEXT("EventSnapshot") || Case == TEXT("EventImmediateUnsubscribe"))
	{
		const bool Immediate = Case == TEXT("EventImmediateUnsubscribe");
		const FName Id = Immediate ? ImmediateEvent : ActorEvent;
		FSub B;
		if (!Ok(F.Listen(*F.A, Id, TEXT("a"),
		                 [&](int32 V)
		                 {
			                 F.Bus->Unregister(*F.B, B);
			                 return Record(V);
		                 })))
			return false;
		if (!Take(*this, TEXT("Install second listener"),
		          F.Listen(*F.B, Id, TEXT("b"), [&](int32 V) { return Record(-V); }), B))
			return false;
		F.Emit(Id, 3);
		F.Emit(Id, 4);
		return TestTrue(TEXT("Removal takes effect at the declared boundary"),
		                Seen == (Immediate ? TArray<int32>{3, 4} : TArray<int32>{3, -3, 4}));
	}
	if (Case == TEXT("EventScalarPayload"))
	{
		if (!Ok(F.Listen(*F.A, ActorEvent, TEXT("integer"), Record)))
			return false;
		for (int32 V : {MIN_int32, 0, MAX_int32})
			F.Actor->ValueChanged(V);
		return TestTrue(TEXT("Signed 32-bit payload survives the wire unchanged"),
		                Seen == TArray<int32>{MIN_int32, 0, MAX_int32});
	}
	if (Case == TEXT("EventPublish"))
	{
		FSub H;
		if (!Take(*this, TEXT("Install destination"), F.Listen(*F.B, ActorEvent, TEXT("publish"), Record), H))
			return false;
		Extension::FEndpoint Cached;
		for (int32 V : {27, 42})
			TestTrue(TEXT("Emit through the World endpoint"),
			         F.Bus->EmitScalar(*F.Actor, ActorEvent, Cached, V) == EErr::None);
		return TestTrue(TEXT("Each explicit publication reached the real listener"), Seen == TArray<int32>{27, 42});
	}
	if (Case == TEXT("EventImmediate"))
	{
		bool InPublisher = false, WasSynchronous = false;
		if (!Ok(F.Listen(*F.A, ActorEvent, TEXT("same-stack"),
		                 [&](int32 V)
		                 {
			                 WasSynchronous = InPublisher;
			                 return Record(V);
		                 })))
			return false;
		InPublisher = true;
		F.Actor->ValueChanged(-4);
		InPublisher = false;
		F.World.Tick();
		return TestTrue(TEXT("Exactly one same-stack callback before next tick"),
		                WasSynchronous && Seen == TArray<int32>{-4});
	}
	if (Case == TEXT("EventUnsubscribe"))
	{
		FSub Removed;
		if (!Take(*this, TEXT("First of two observers"), F.Listen(*F.A, ActorEvent, TEXT("drop"), Record), Removed) ||
		    !Ok(F.Listen(*F.B, ActorEvent, TEXT("keep"), [&](int32 V) { return Record(-V); })))
			return false;
		F.Bus->Unregister(*F.A, Removed);
		F.Actor->ValueChanged(6);
		return TestTrue(TEXT("Removing one subscription preserves the other"), Seen == TArray<int32>{-6});
	}
	FSub Token;
	const bool Queue = Case == TEXT("EventNextTick");
	const FName Id = Queue ? QueuedEvent : ActorEvent;
	if (!Take(*this, TEXT("Subscribe to declared Event"), F.Listen(*F.A, Id, TEXT("listener"), Record), Token))
		return false;
	TestTrue(TEXT("Token active after registration"),
	         F.Bus->GetSubscriptionStatus(*F.A, Token) == Extension::ESubscriptionStatus::Active);
	if (Queue)
	{
		F.Emit(Id, 12);
		F.Emit(Id, -9);
		TestTrue(TEXT("NextTick does not dispatch synchronously"), Seen.IsEmpty());
		F.World.Tick();
	}
	else
	{
		F.Actor->ValueChanged(12);
		F.Actor->ValueChanged(-9);
	}
	TestTrue(TEXT("Both signed values delivered exactly once"), Seen == TArray<int32>{12, -9});
	F.Bus->Unregister(*F.A, Token);
	F.Emit(Id, 273);
	if (Queue)
		F.World.Tick();
	return TestTrue(TEXT("No delivery after release"), Seen.Num() == 2 && F.Bus->GetSubscriptionStatus(*F.A, Token) ==
	                                                                          Extension::ESubscriptionStatus::Inactive);
}
} // namespace Mod::Tests
#endif
