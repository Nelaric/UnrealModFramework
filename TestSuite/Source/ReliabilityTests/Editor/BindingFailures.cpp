// Copyright (c) 2026 Nelaric Contributors
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Async/Async.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "ModTestRegistry.h"

namespace Mod::Tests
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FReliabilityInvalidCallerTest,
                                 "Nelaric.TestSuite.Runtime.ReliabilityTests.Editor.API.InvalidCaller",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FReliabilityInvalidCallerTest::RunTest(const FString&)
{
	FTestRegistry Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	ExpectError(*this, TEXT("Unissued caller cannot bind a registered provider"),
	            Fixture.Registry.BindProvider(Fixture.TypeId(), Fixture.Signature, API::FCaller{}),
	            API::EError::BindingExpired);
	return ExpectError(*this, TEXT("Valid caller unaffected"), Fixture.Enter(Fixture.Binding), API::EError::None);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FReliabilityExpiredCallerTest,
                                 "Nelaric.TestSuite.Runtime.ReliabilityTests.Editor.API.ExpiredCaller",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FReliabilityExpiredCallerTest::RunTest(const FString&)
{
	FTestRegistry Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	API::FNativeContext Context;
	if (!Take(*this, TEXT("Open native context"), API::FNativeAccess::Open(Fixture.Registry, Fixture.Caller), Context))
	{
		return false;
	}
	ExpectError(*this, TEXT("Revoke the caller"), Fixture.Registry.RevokeCaller(Fixture.Caller), API::EError::None);
	ExpectError(*this, TEXT("Native context expires with its caller"),
	            API::FNativeAccess::Resolve(Context.Context, Context.Scope, Fixture.TypeId(), Fixture.Signature),
	            API::EError::BindingExpired);
	return ExpectError(*this, TEXT("Former caller cannot obtain a fresh native context"),
	                   API::FNativeAccess::Open(Fixture.Registry, Fixture.Caller), API::EError::BindingExpired);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FReliabilityExpiredObjectTest,
                                 "Nelaric.TestSuite.Runtime.ReliabilityTests.Editor.API.ExpiredObject",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FReliabilityExpiredObjectTest::RunTest(const FString&)
{
	FTestRegistry Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	Fixture.Object->MarkAsGarbage();
	ExpectError(*this, TEXT("Old binding does not reach a destroyed UObject"), Fixture.Enter(Fixture.Binding),
	            API::EError::ObjectUnavailable);
	return ExpectError(*this, TEXT("Destroyed provider cannot be bound again"),
	                   Fixture.Registry.BindProvider(Fixture.TypeId(), Fixture.Signature, Fixture.Caller),
	                   API::EError::ObjectUnavailable);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FReliabilityExpiredWorldTest,
                                 "Nelaric.TestSuite.Runtime.ReliabilityTests.Editor.API.ExpiredWorld",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FReliabilityExpiredWorldTest::RunTest(const FString&)
{
	FTestRegistry Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	Fixture.World.Close();
	return ExpectError(*this, TEXT("A destroyed World invalidates its prior binding immediately"),
	                   Fixture.Enter(Fixture.Binding), API::EError::BindingExpired);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FReliabilityCrossWorldAccessTest,
                                 "Nelaric.TestSuite.Runtime.ReliabilityTests.Editor.API.CrossWorldAccess",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FReliabilityCrossWorldAccessTest::RunTest(const FString&)
{
	FTestRegistry Fixture;
	FTestWorld Other;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	const AActor* ForeignActor = Other.Get().SpawnActor<AActor>();
	if (!TestNotNull(TEXT("Spawn foreign actor"), ForeignActor))
	{
		return false;
	}
	ExpectError(*this, TEXT("Reject object input from another World"),
	            API::FHostAccess::ValidateObjectInput(Fixture.Binding, ForeignActor), API::EError::ScopeMismatch);
	return ExpectError(*this, TEXT("The original binding is still usable"), Fixture.Enter(Fixture.Binding),
	                   API::EError::None);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FReliabilityCrossContextTokenTest,
                                 "Nelaric.TestSuite.Runtime.ReliabilityTests.Editor.API.CrossContextToken",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FReliabilityCrossContextTokenTest::RunTest(const FString&)
{
	FTestRegistry Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	API::FCaller OtherCaller;
	API::FNativeContext First;
	API::FNativeContext Other;
	uint64 Object = 0;
	if (!Take(*this, TEXT("Issue second caller"), Fixture.Registry.CreateCaller(Fixture.Scope, {}), OtherCaller) ||
	    !Take(*this, TEXT("Open first caller context"), API::FNativeAccess::Open(Fixture.Registry, Fixture.Caller),
	          First) ||
	    !Take(*this, TEXT("Open second caller context"), API::FNativeAccess::Open(Fixture.Registry, OtherCaller),
	          Other) ||
	    !Take(*this, TEXT("Publish in first context"), API::FNativeAccess::Publish(First.Context, Fixture.Binding),
	          Object))
	{
		return false;
	}
	ExpectError(*this, TEXT("Object token is unknown in the second context"),
	            API::FNativeAccess::ResolveObject(Other.Context, Object, Fixture.TypeId(), Fixture.Signature),
	            API::EError::NotRegistered);
	ExpectError(*this, TEXT("Cannot publish another caller's binding"),
	            API::FNativeAccess::Publish(Other.Context, Fixture.Binding), API::EError::ScopeMismatch);
	return ExpectError(*this, TEXT("First context still resolves its own token"),
	                   API::FNativeAccess::ResolveObject(First.Context, Object, Fixture.TypeId(), Fixture.Signature),
	                   API::EError::None);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FReliabilityStaleObjectTokenTest,
                                 "Nelaric.TestSuite.Runtime.ReliabilityTests.Editor.API.StaleObjectToken",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FReliabilityStaleObjectTokenTest::RunTest(const FString&)
{
	FTestRegistry Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	API::FNativeContext Context;
	uint64 Old = 0;
	uint64 New = 0;
	if (!Take(*this, TEXT("Open context"), API::FNativeAccess::Open(Fixture.Registry, Fixture.Caller), Context) ||
	    !Take(*this, TEXT("Publish first token"), API::FNativeAccess::Publish(Context.Context, Fixture.Binding), Old) ||
	    !ExpectError(*this, TEXT("Release first token"), API::FNativeAccess::Release(Context.Context, Old),
	                 API::EError::None) ||
	    !Take(*this, TEXT("Republish same object"), API::FNativeAccess::Publish(Context.Context, Fixture.Binding), New))
	{
		return false;
	}
	TestNotEqual(TEXT("Reissued object gets a new token"), Old, New);
	ExpectError(*this, TEXT("Stale token cannot release new binding"),
	            API::FNativeAccess::Release(Context.Context, Old), API::EError::BindingExpired);
	return ExpectError(*this, TEXT("New handle resolves after stale release"),
	                   API::FNativeAccess::ResolveObject(Context.Context, New, Fixture.TypeId(), Fixture.Signature),
	                   API::EError::None);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FReliabilitySignatureMismatchTest,
                                 "Nelaric.TestSuite.Runtime.ReliabilityTests.Editor.API.SignatureMismatch",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FReliabilitySignatureMismatchTest::RunTest(const FString&)
{
	FTestRegistry Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	API::FNativeContext Context;
	uint64 Token = 0;
	if (!Take(*this, TEXT("Open context"), API::FNativeAccess::Open(Fixture.Registry, Fixture.Caller), Context) ||
	    !Take(*this, TEXT("Publish token"), API::FNativeAccess::Publish(Context.Context, Fixture.Binding), Token))
	{
		return false;
	}
	ExpectError(*this, TEXT("Reject stale ABI signature on call entry"),
	            API::FNativeAccess::ResolveObject(Context.Context, Token, Fixture.TypeId(), TEXT("OtherSignature")),
	            API::EError::SignatureMismatch);
	return ExpectError(*this, TEXT("A rejected signature keeps valid native token live"),
	                   API::FNativeAccess::ResolveObject(Context.Context, Token, Fixture.TypeId(), Fixture.Signature),
	                   API::EError::None);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FReliabilityWrongThreadTest,
                                 "Nelaric.TestSuite.Runtime.ReliabilityTests.Editor.API.WrongThread",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FReliabilityWrongThreadTest::RunTest(const FString&)
{
	FTestRegistry Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	const auto Result = Async(EAsyncExecution::ThreadPool, [&Fixture] { return Fixture.Enter(Fixture.Binding); }).Get();
	ExpectError(*this, TEXT("Call validation on a non-game thread"), Result, API::EError::WrongThread);
	return ExpectError(*this, TEXT("Call still works on the Game Thread"), Fixture.Enter(Fixture.Binding),
	                   API::EError::None);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FReliabilityDuplicateReleaseTest,
                                 "Nelaric.TestSuite.Runtime.ReliabilityTests.Editor.API.DuplicateRelease",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FReliabilityDuplicateReleaseTest::RunTest(const FString&)
{
	FTestRegistry Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	API::FNativeContext Context;
	if (!Take(*this, TEXT("Open context"), API::FNativeAccess::Open(Fixture.Registry, Fixture.Caller), Context))
	{
		return false;
	}
	ExpectError(*this, TEXT("First close succeeds"), API::FNativeAccess::Close(Context.Context), API::EError::None);
	ExpectError(*this, TEXT("Second close reports expiry"), API::FNativeAccess::Close(Context.Context),
	            API::EError::BindingExpired);
	return ExpectError(*this, TEXT("Releasing native tokens does not revoke the caller"),
	                   Fixture.Enter(Fixture.Binding), API::EError::None);
}

} // namespace Mod::Tests

#endif
