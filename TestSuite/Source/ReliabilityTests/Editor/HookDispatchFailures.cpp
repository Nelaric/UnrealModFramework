// Copyright (c) 2026 Nelaric Contributors
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS && !MOD_API_BOOTSTRAP && __has_include("ModTestActor.h")
#include "../../Infrastructure/Fixtures/Dispatch.h"

namespace Mod::Tests
{
IMPLEMENT_COMPLEX_AUTOMATION_TEST(FReliabilityTestsHookHostCases, "Nelaric.TestSuite.Host.ReliabilityTests.Editor.Hook",
                                  EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
void FReliabilityTestsHookHostCases::GetTests(TArray<FString>& Names, TArray<FString>& Commands) const
{
	for (const TCHAR* Name :
	     {TEXT("HookReentrantCall"), TEXT("HookOrderingCycle"), TEXT("HookReplaceConflict"), TEXT("HookNextTwice"),
	      TEXT("HookExpiredNext"), TEXT("HookPreFailure"), TEXT("HookOnFailure"), TEXT("HookPostFailure"),
	      TEXT("HookRemovalDuringDispatch"), TEXT("HookShutdownDuringDispatch")})
	{
		Names.Add(Name);
		Commands.Add(Name);
	}
}
bool FReliabilityTestsHookHostCases::RunTest(const FString& Case)
{

	FDispatch F;
	if (!F.Open(*this))
		return false;
	auto Ok = [&](const auto& R) { return ExpectError(*this, TEXT("Set up live handler"), R, EErr::None); };
	if (Case == TEXT("HookReplaceConflict") || Case == TEXT("HookOrderingCycle"))
	{
		if (Case == TEXT("HookReplaceConflict"))
		{
			auto Replace = [](int32 V) -> FCore { return {V + 3, EErr::None, false}; };
			if (!Ok(F.Replace(*F.A, TEXT("one"), Replace)))
				return false;
			AddExpectedError(TEXT("replacement"), EAutomationExpectedErrorFlags::Contains, 1);
			ExpectError(*this, TEXT("Two replacements conflict"), F.Replace(*F.B, TEXT("two"), Replace),
			            EErr::Conflict);
			TestEqual(TEXT("Last published replacement survives"), F.Call().Value, 13);
			return TestEqual(TEXT("No core reached"), F.Actor->GetValue(), 100);
		}
		auto Observe = [&](int32) -> FDecision
		{
			F.Trace.Add(TEXT("first"));
			return {};
		};
		Extension::FOrder A, B;
		A.Before.Add(TEXT("b"));
		B.Before.Add(TEXT("a"));
		if (!Ok(F.Hook(*F.A, TEXT("one"), EStage::Pre, Observe, EOp::None, A)))
			return false;
		AddExpectedError(TEXT("Unsatisfied ordering constraints"), EAutomationExpectedErrorFlags::Contains, 1);
		ExpectError(*this, TEXT("Cyclic order rejected"), F.Hook(*F.B, TEXT("two"), EStage::Pre, Observe, EOp::None, B),
		            EErr::Conflict);
		TestEqual(TEXT("Published snapshot remains callable"), F.Call().Value, 110);
		return TestEqual(TEXT("Only first handler remains"), F.Trace.Num(), 2);
	}
	if (Case == TEXT("HookNextTwice") || Case == TEXT("HookExpiredNext"))
	{
		FNext Retained;
		bool Twice = Case == TEXT("HookNextTwice");
		EErr Second = EErr::None;
		if (!Ok(F.On(*F.A, TEXT("wrap"),
		             [&](int32 V, const FNext& Next)
		             {
			             Retained = Next;
			             auto R = Next(V);
			             if (Twice)
				             Second = Next(V).Error;
			             return R;
		             })))
			return false;
		const auto R = F.Call();
		TestTrue(TEXT("Outer call reports continuation misuse"),
		         R.bCommitted && R.Error == (Twice ? EErr::ReentrantCall : EErr::None));
		if (Twice)
			TestTrue(TEXT("Second Next rejected"), Second == EErr::ReentrantCall);
		if (!TestTrue(TEXT("Continuation captured"), bool(Retained)))
			return false;
		TestTrue(TEXT("Next expires on return"), Retained(1000).Error == EErr::BindingExpired);
		return TestTrue(TEXT("Core executes once"), F.Cores == 1 && F.Actor->GetValue() == 110);
	}
	if (Case == TEXT("HookReentrantCall"))
	{
		EErr Inner = EErr::None;
		bool Inside = false;
		if (!Ok(F.Hook(*F.A, TEXT("recursive"), EStage::Pre,
		               [&](int32) -> FDecision
		               {
			               if (!Inside)
			               {
				               TGuardValue<bool> Guard(Inside, true);
				               Inner = F.Call(99).Error;
			               }
			               return {};
		               })))
			return false;
		const auto R = F.Call();
		return TestTrue(TEXT("Inner call rejected, outer call commits once"),
		                Inner == EErr::ReentrantCall && R.Error == EErr::None && F.Cores == 1 &&
		                    F.Actor->GetValue() == 110);
	}
	if (Case == TEXT("HookRemovalDuringDispatch"))
	{
		FSub Token;
		int32 Calls = 0;
		if (!Take(*this, TEXT("Register self-removing Pre"),
		          F.Hook(*F.A, TEXT("once"), EStage::Pre,
		                 [&](int32) -> FDecision
		                 {
			                 ++Calls;
			                 F.Bus->Unregister(*F.A, Token);
			                 return {};
		                 }),
		          Token))
			return false;
		F.Call();
		F.Call();
		return TestTrue(TEXT("Removal published at boundary"),
		                Calls == 1 && F.Cores == 2 && F.Actor->GetValue() == 120 &&
		                    F.Bus->GetSubscriptionStatus(*F.A, Token) == Extension::ESubscriptionStatus::Inactive);
	}
	if (Case == TEXT("HookShutdownDuringDispatch"))
	{
		if (!Ok(F.Hook(*F.A, TEXT("stop"), EStage::Post,
		               [&](int32) -> FDecision
		               {
			               F.Bus->Stop();
			               return {};
		               })))
			return false;
		auto R = F.Call();
		TestTrue(TEXT("Commit before shutdown survives"), R.bCommitted && F.Actor->GetValue() == 110);
		return TestTrue(TEXT("World closed to new entries"),
		                !F.Bus->IsReady() && F.Call().Error == EErr::BindingExpired && F.Cores == 1);
	}
	const bool Post = Case == TEXT("HookPostFailure");
	FSub Token;
	if (Case == TEXT("HookOnFailure"))
	{
		if (!Take(*this, TEXT("Failing replacement"),
		          F.Replace(*F.A, TEXT("fail"), [](int32) -> FCore { return {0, EErr::CallbackFailed, false}; }),
		          Token))
			return false;
	}
	else if (!Take(*this, TEXT("Failing stage"),
	               F.Hook(*F.A, TEXT("fail"), Post ? EStage::Post : EStage::Pre,
	                      [](int32) -> FDecision { return {{}, EErr::CallbackFailed}; }),
	               Token))
		return false;
	int32 Later = 0;
	if (!Ok(F.Hook(*F.B, TEXT("later"), EStage::Post,
	               [&](int32) -> FDecision
	               {
		               ++Later;
		               return {};
	               })))
		return false;
	auto R = F.Call();
	TestTrue(TEXT("Failure category and commit boundary"),
	         R.Error == EErr::CallbackFailed && R.bCommitted == Post && F.Cores == int32(Post) && Later == 0);
	TestEqual(TEXT("Failed call state"), F.Actor->GetValue(), Post ? 110 : 100);
	F.Bus->Unregister(*F.A, Token);
	R = F.Call(1);
	return TestTrue(TEXT("Subsequent call recovers"),
	                R.Error == EErr::None && R.Value == (Post ? 111 : 101) && Later == 1);
}
} // namespace Mod::Tests
#endif
