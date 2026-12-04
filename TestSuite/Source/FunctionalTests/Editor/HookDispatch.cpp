// Copyright (c) 2026 Nelaric Contributors
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS && !MOD_API_BOOTSTRAP && __has_include("ModTestActor.h")
#include "../../Infrastructure/Fixtures/Dispatch.h"

#include <type_traits>

namespace Mod::Tests
{
namespace
{
template <class T> void AppendArgument(TArray<uint8>& Bytes, const T& Value)
{
	if constexpr (std::is_same_v<T, bool>)
	{
		Bytes.Add(Value ? 1 : 0);
	}
	else
	{
		Bytes.Append(reinterpret_cast<const uint8*>(&Value), sizeof(Value));
	}
}

template <class TResult> using TSignatureResult = std::conditional_t<std::is_void_v<TResult>, uint8, TResult>;

template <class TResult, class... TArguments>
bool CheckSignature(FAutomationTestBase& Test, const TCHAR* Member, TResult (AModTestActor::*Call)(TArguments...),
                    int32 ExpectedValue, TSignatureResult<TResult> ExpectedResult, TArguments... Arguments)
{
	using Extension::FPayload;
	using FCalls = Extension::THandlerCalls<FPayload>;
	TArray<uint8> Before;
	(AppendArgument(Before, Arguments), ...);
	TArray<uint8> After = Before;
	Before.AddZeroed(sizeof(ExpectedResult));
	AppendArgument(After, ExpectedResult);
	FDispatch F;
	const FName Id(FString(TEXT("hook/ue.common.modtestactor/")) + Member);
	if (!F.Open(Test, Id))
	{
		return false;
	}

	auto Observe = [&](const TCHAR* Name, const TArray<uint8>& Expected, int32 Calls, int32 Value)
	{
		FCalls Observer;
		Observer.Hook = [&, Name, Calls, Value](FPayload Packet) -> Extension::THookDecision<FPayload>
		{
			F.Trace.Add(Name);
			const auto Bytes = Packet.GetNativeCall();
			Test.TestTrue(
			    FString::Printf(TEXT("%s receives inputs in declaration order and the expected result slot"), Name),
			    Bytes.Num() == Expected.Num() &&
			        FMemory::Memcmp(Bytes.GetData(), Expected.GetData(), Bytes.Num()) == 0);
			Test.TestEqual(FString::Printf(TEXT("%s observes the original call count"), Name),
			               F.Actor->GetChangeCalls(), Calls);
			Test.TestEqual(FString::Printf(TEXT("%s observes actor state"), Name), F.Actor->GetValue(), Value);
			return {};
		};
		return Observer;
	};
	if (!ExpectError(Test, TEXT("Register Pre callback"),
	                 F.Add(*F.A, Id, TEXT("pre"), EStage::Pre, EOp::None, Observe(TEXT("Pre"), Before, 0, 100)),
	                 EErr::None) ||
	    !ExpectError(
	        Test, TEXT("Register Post callback"),
	        F.Add(*F.A, Id, TEXT("post"), EStage::Post, EOp::None, Observe(TEXT("Post"), After, 1, ExpectedValue)),
	        EErr::None))
	{
		return false;
	}
	if constexpr (std::is_void_v<TResult>)
	{
		(F.Actor->*Call)(Arguments...);
	}
	else
	{
		Test.TestEqual(TEXT("Caller receives the original result"), (F.Actor->*Call)(Arguments...), ExpectedResult);
	}
	Test.TestEqual(TEXT("Original body executes once"), F.Actor->GetChangeCalls(), 1);
	Test.TestEqual(TEXT("Original body commits the expected state"), F.Actor->GetValue(), ExpectedValue);
	return Test.TestEqual(TEXT("Pre and Post each execute once in order"), FString::Join(F.Trace, TEXT(",")),
	                      FString(TEXT("Pre,Post")));
}
struct FSignatureCase
{
	const TCHAR* Name;
	bool (*Check)(FAutomationTestBase&);
};

const FSignatureCase SignatureCases[]{
    {TEXT("Hook0Void"), [](FAutomationTestBase& Test)
     { return CheckSignature(Test, TEXT("hook0-void"), &AModTestActor::Hook0Void, 102, uint8{0}); }},
    {TEXT("Hook0Value"), [](FAutomationTestBase& Test)
     { return CheckSignature(Test, TEXT("hook0-value"), &AModTestActor::Hook0Value, 103, 103); }},
    {TEXT("Hook1Void"), [](FAutomationTestBase& Test)
     { return CheckSignature(Test, TEXT("hook1-void"), &AModTestActor::Hook1Void, 93, uint8{0}, int32{-7}); }},
    {TEXT("Hook1Value"), [](FAutomationTestBase& Test)
     { return CheckSignature(Test, TEXT("hook1-value"), &AModTestActor::Hook1Value, 109, 109.5, uint8{9}); }},
    {TEXT("Hook2Void"), [](FAutomationTestBase& Test)
     { return CheckSignature(Test, TEXT("hook2-void"), &AModTestActor::Hook2Void, 110, uint8{0}, int32{7}, true); }},
    {TEXT("Hook2Value"), [](FAutomationTestBase& Test)
     { return CheckSignature(Test, TEXT("hook2-value"), &AModTestActor::Hook2Value, 106, 106.25f, int32{-2}, 8.5); }},
    {TEXT("Hook3Void"),
     [](FAutomationTestBase& Test) {
	     return CheckSignature(Test, TEXT("hook3-void"), &AModTestActor::Hook3Void, 101, uint8{0}, int32{-4}, false,
	                           7.5f);
     }},
    {TEXT("Hook3Value"),
     [](FAutomationTestBase& Test)
     {
	     return CheckSignature(Test, TEXT("hook3-value"), &AModTestActor::Hook3Value, 103, int64{0x100000000LL} + 103,
	                           int32{-3}, uint8{4}, 2.5);
     }},
    {TEXT("Hook4Void"),
     [](FAutomationTestBase& Test)
     {
	     return CheckSignature(Test, TEXT("hook4-void"), &AModTestActor::Hook4Void, 116, uint8{0}, int32{5}, true,
	                           -2.5f, uint8{8});
     }},
    {TEXT("Hook4Value"),
     [](FAutomationTestBase& Test)
     {
	     return CheckSignature(Test, TEXT("hook4-value"), &AModTestActor::Hook4Value, 102, 102.125, int32{-9}, false,
	                           6.25f, uint8{7});
     }},
};
} // namespace

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FFunctionalTestsHookHostCases, "Nelaric.TestSuite.Host.FunctionalTests.Editor.Hook",
                                  EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
void FFunctionalTestsHookHostCases::GetTests(TArray<FString>& Names, TArray<FString>& Commands) const
{
	for (const TCHAR* Name :
	     {TEXT("HookPre"), TEXT("HookOn"), TEXT("HookPost"), TEXT("HookStageOrder"), TEXT("HookModifyInputs"),
	      TEXT("HookModifyResult"), TEXT("HookCancel"), TEXT("HookReplace"), TEXT("HookWrap"), TEXT("HookNestedWrap"),
	      TEXT("HookPriority"), TEXT("HookOrdering"), TEXT("HookDeterminism"), TEXT("HookPermission"),
	      TEXT("HookCompatibleNames"), TEXT("HookCommitState")})
	{
		Names.Add(Name);
		Commands.Add(Name);
	}
	for (const FSignatureCase& Signature : SignatureCases)
	{
		Names.Add(Signature.Name);
		Commands.Add(Signature.Name);
	}
}
bool FFunctionalTestsHookHostCases::RunTest(const FString& Case)
{
	for (const FSignatureCase& Signature : SignatureCases)
	{
		if (Case == Signature.Name)
		{
			return Signature.Check(*this);
		}
	}

	FDispatch F;
	if (!F.Open(*this))
		return false;
	auto Good = [&](const auto& R) { return ExpectError(*this, TEXT("Register requested handler"), R, EErr::None); };
	auto Pre = [&](int32 V) -> FDecision
	{
		F.Trace.Add(FString::Printf(TEXT("pre:%d"), V));
		return {V + 10};
	};
	auto Post = [&](int32 V) -> FDecision
	{
		F.Trace.Add(FString::Printf(TEXT("post:%d"), V));
		return {};
	};
	if (Case == TEXT("HookPre"))
	{
		int32 Seen = 0, StateBefore = 0;
		if (!Good(F.Hook(
		        *F.A, TEXT("observe"), EStage::Pre,
		        [&](int32 V) -> FDecision
		        {
			        Seen = V;
			        StateBefore = F.Actor->GetValue();
			        return {};
		        },
		        EOp::None, {}, ActorHook)))
			return false;
		const int32 Result = F.Actor->ChangeValue(11);
		return TestTrue(TEXT("Pre observes the original input and business state before the real core"),
		                Seen == 11 && StateBefore == 100 && Result == 111 && F.Actor->GetChangeCalls() == 1);
	}
	if (Case == TEXT("HookCompatibleNames") || Case == TEXT("HookModifyInputs"))
	{
		const FName Id =
		    Case == TEXT("HookCompatibleNames") ? FName(TEXT("hook/ue.common.modtestactor/apply-delta")) : ActorHook;
		if (!Good(F.Hook(*F.A, TEXT("adjust"), EStage::Pre, Pre, EOp::ModifyInputs, {}, Id)))
			return false;
		TestEqual(TEXT("Generated member sees the changed input"), F.Actor->ChangeValue(10), 120);
		TestEqual(TEXT("Original core executes once"), F.Actor->GetChangeCalls(), 1);
		TestEqual(TEXT("Pre observed the original input"), FString::Join(F.Trace, TEXT(",")), FString(TEXT("pre:10")));
		return TestEqual(TEXT("Actor commit"), F.Actor->GetValue(), 120);
	}
	if (Case == TEXT("HookPermission"))
	{
		ExpectError(*this, TEXT("Ungrantable write"),
		            F.Hook(*F.Denied, TEXT("deny"), EStage::Pre, Pre, EOp::ModifyInputs), EErr::PermissionDenied);
		ExpectError(*this, TEXT("Ordinary observation grant cannot modify inputs"),
		            F.Hook(*F.Observer, TEXT("modify"), EStage::Pre, Pre, EOp::ModifyInputs), EErr::PermissionDenied);
		if (!Good(F.Hook(*F.Observer, TEXT("observe"), EStage::Pre, [](int32) -> FDecision { return {}; })))
			return false;
		TestEqual(TEXT("Rejected write never dispatches"), F.Call().Value, 110);
		if (!Good(F.Hook(*F.A, TEXT("allow"), EStage::Pre, Pre, EOp::ModifyInputs)))
			return false;
		return TestEqual(TEXT("Authorized write reaches the core"), F.Call().Value, 130);
	}
	if (Case == TEXT("HookCancel"))
	{
		if (!Good(F.Hook(
		        *F.A, TEXT("cancel"), EStage::Pre, [](int32) -> FDecision { return {77, EErr::None, true}; },
		        EOp::Cancel)) ||
		    !Good(F.Hook(*F.B, TEXT("post"), EStage::Post, Post)))
			return false;
		auto R = F.Call();
		TestTrue(TEXT("Cancellation result"), R.bCancelled && !R.bCommitted && R.Error == EErr::None && R.Value == 77);
		TestEqual(TEXT("No core or Post after cancellation"), F.Trace.Num(), 0);
		return TestEqual(TEXT("Cancelled change leaves state untouched"), F.Actor->GetValue(), 100);
	}
	if (Case == TEXT("HookOn"))
	{
		int32 Before = 0, After = 0;
		if (!Good(F.On(*F.A, TEXT("around-core"),
		               [&](int32 V, const FNext& Next)
		               {
			               Before = F.Actor->GetValue();
			               auto R = Next(V);
			               After = F.Actor->GetValue();
			               return R;
		               })))
			return false;
		auto R = F.Call(9);
		return TestTrue(TEXT("On receives control around the same core invocation"),
		                Before == 100 && After == 109 && R.bCommitted && R.Value == 109 && F.Cores == 1);
	}
	if (Case == TEXT("HookReplace"))
	{
		if (!Good(F.Replace(*F.A, TEXT("replacement"),
		                    [&](int32 V) -> FCore
		                    {
			                    F.Trace.Add(TEXT("replacement"));
			                    return {F.Actor->UnobservedChange(V * 3), EErr::None, true};
		                    })))
			return false;
		auto R = F.Call();
		TestTrue(TEXT("Replacement commits its own result"), R.bCommitted && R.Error == EErr::None && R.Value == 130);
		TestEqual(TEXT("Original was bypassed"), F.Cores, 0);
		return TestEqual(TEXT("Replacement changed actor"), F.Actor->GetValue(), 130);
	}
	if (Case == TEXT("HookPriority") || Case == TEXT("HookOrdering") || Case == TEXT("HookDeterminism"))
	{
		const bool Edges = Case == TEXT("HookOrdering");
		const bool Tie = Case == TEXT("HookDeterminism");
		auto Install = [&](bool Reverse, FSub& A, FSub& B)
		{
			auto H = [&](bool First, FSub& Token)
			{
				Extension::FOrder Order;
				Order.Priority = Tie ? 0 : (First ? 10 : 0);
				if (Edges && First)
					Order.Before.Add(TEXT("b"));
				return Take(*this, TEXT("Register ordered handler"),
				            F.Hook(
				                First ? *F.A : *F.B, TEXT("observe"), EStage::Pre,
				                [&, First](int32) -> FDecision
				                {
					                F.Trace.Add(First ? TEXT("a") : TEXT("b"));
					                return {};
				                },
				                EOp::None, Order),
				            Token);
			};
			return Reverse ? (H(false, B) && H(true, A)) : (H(true, A) && H(false, B));
		};
		for (int32 Round = 0; Round < 2; ++Round)
		{
			FSub A, B;
			if (!Install(Round == 0, A, B))
				return false;
			F.Trace.Reset();
			TestEqual(TEXT("Core reached with unchanged input"), F.Call().Value, 110 + Round * 10);
			TestEqual(TEXT("Dispatch order is independent of insertion"), FString::Join(F.Trace, TEXT(",")),
			          FString(Edges || Tie ? TEXT("a,b,core:10") : TEXT("b,a,core:10")));
			F.Bus->Unregister(*F.A, A);
			F.Bus->Unregister(*F.B, B);
		}
		return true;
	}
	if (Case == TEXT("HookPost") || Case == TEXT("HookModifyResult") || Case == TEXT("HookCommitState"))
	{
		const bool Modify = Case == TEXT("HookModifyResult");
		int32 Saw = 0;
		if (!Good(F.Hook(
		        *F.A, TEXT("post"), EStage::Post,
		        [&](int32 V) -> FDecision
		        {
			        Saw = V;
			        if (Modify)
				        return {V + 5};
			        return {};
		        },
		        Modify ? EOp::ModifyResult : EOp::None)))
			return false;
		auto R = F.Call();
		TestEqual(TEXT("Post receives committed core result"), Saw, 110);
		TestEqual(TEXT("Caller result"), R.Value, Modify ? 115 : 110);
		TestTrue(TEXT("Exactly one committed core"),
		         R.bCommitted && !R.bCancelled && R.Error == EErr::None && F.Cores == 1);
		return TestEqual(TEXT("Result projection does not replay business mutation"), F.Actor->GetValue(), 110);
	}
	const bool Nested = Case == TEXT("HookNestedWrap");
	const bool All = Case == TEXT("HookStageOrder");
	if (All && !Good(F.Hook(*F.A, TEXT("pre"), EStage::Pre, Pre, EOp::ModifyInputs)))
		return false;
	if (!Good(F.On(*F.A, TEXT("outer"),
	               [&](int32 V, const FNext& Next) -> FCore
	               {
		               F.Trace.Add(TEXT("outer-in"));
		               auto R = Next(V + 1);
		               F.Trace.Add(TEXT("outer-out"));
		               return R;
	               })))
		return false;
	if (Nested && !Good(F.On(*F.B, TEXT("inner"),
	                         [&](int32 V, const FNext& Next) -> FCore
	                         {
		                         F.Trace.Add(TEXT("inner-in"));
		                         auto R = Next(V * 2);
		                         F.Trace.Add(TEXT("inner-out"));
		                         return R;
	                         })))
		return false;
	if (All && !Good(F.Hook(*F.B, TEXT("post"), EStage::Post, Post)))
		return false;
	const auto R = F.Call();
	const int32 Expected = All ? 121 : Nested ? 122 : 111;
	const FString Order = All      ? TEXT("pre:10,outer-in,core:21,outer-out,post:121")
	                      : Nested ? TEXT("outer-in,inner-in,core:22,inner-out,outer-out")
	                               : TEXT("outer-in,core:11,outer-out");
	TestEqual(TEXT("Entry, continuation, exit and Post order"), FString::Join(F.Trace, TEXT(",")), Order);
	TestTrue(TEXT("Successful committed result"),
	         R.bCommitted && R.Error == EErr::None && R.Value == Expected && F.Cores == 1);
	return TestEqual(TEXT("Committed business state"), F.Actor->GetValue(), Expected);
}
} // namespace Mod::Tests
#endif
