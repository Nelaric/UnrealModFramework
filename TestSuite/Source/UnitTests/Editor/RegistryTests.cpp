// Copyright (c) 2026 Nelaric Contributors
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Engine/Engine.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "ModTestRegistry.h"
#include "ModTestTypes.h"

namespace Mod::Tests
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnitResultTest, "Nelaric.TestSuite.Runtime.UnitTests.Editor.Registry.Result",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnitResultTest::RunTest(const FString&)
{
	const auto Success = TModResult<FString>::Success(TEXT("value"));
	const auto Failure = TModResult<FString>::Failure(API::EError::PermissionDenied);
	TestTrue(TEXT("Success has a value"), Success.IsSuccess());
	TestEqual(TEXT("Success carries its value"), Success.GetValue(), FString(TEXT("value")));
	ExpectError(*this, TEXT("Success status"), Success, API::EError::None);
	TestFalse(TEXT("Failure is not successful"), Failure.IsSuccess());
	ExpectError(*this, TEXT("Failure preserves its category"), Failure, API::EError::PermissionDenied);
	TestTrue(TEXT("Void success"), TModResult<void>::Success().IsSuccess());
	return ExpectError(*this, TEXT("Void failure preserves its category"),
	                   TModResult<void>::Failure(API::EError::WrongThread), API::EError::WrongThread);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnitTypeRegistryTest,
                                 "Nelaric.TestSuite.Runtime.UnitTests.Editor.Registry.TypeRegistry",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnitTypeRegistryTest::RunTest(const FString&)
{
	FTestRegistry Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	Fixture.Type.Reset();
	ExpectError(*this, TEXT("Existing view revoked after type removal"), Fixture.Enter(Fixture.Binding),
	            API::EError::BindingExpired);
	return ExpectError(*this, TEXT("Removed type cannot issue views"),
	                   Fixture.Registry.BindProvider(Fixture.TypeId(), Fixture.Signature, Fixture.Caller),
	                   API::EError::NotRegistered);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnitDuplicateTypeTest,
                                 "Nelaric.TestSuite.Runtime.UnitTests.Editor.Registry.DuplicateType",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnitDuplicateTypeTest::RunTest(const FString&)
{
	FTestRegistry Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	auto Duplicate = Fixture.Describe();
	Duplicate.Signature = TEXT("conflicting-signature");
	ExpectError(*this, TEXT("A live type ID cannot be replaced"), Fixture.Registry.RegisterType(MoveTemp(Duplicate)),
	            API::EError::InvalidArgument);
	return ExpectError(*this, TEXT("Existing registry binding still works"), Fixture.Enter(Fixture.Binding),
	                   API::EError::None);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnitProviderRegistryTest,
                                 "Nelaric.TestSuite.Runtime.UnitTests.Editor.Registry.ProviderRegistry",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnitProviderRegistryTest::RunTest(const FString&)
{
	FTestRegistry Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	Fixture.Provider.Reset();
	ExpectError(*this, TEXT("Provider removal invalidates an existing view"), Fixture.Enter(Fixture.Binding),
	            API::EError::BindingExpired);
	return ExpectError(*this, TEXT("No new view for the removed provider"),
	                   Fixture.Registry.BindProvider(Fixture.TypeId(), Fixture.Signature, Fixture.Caller),
	                   API::EError::NotRegistered);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnitProviderSignatureTest,
                                 "Nelaric.TestSuite.Runtime.UnitTests.Editor.Registry.ProviderSignature",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnitProviderSignatureTest::RunTest(const FString&)
{
	FTestRegistry Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	ExpectError(*this, TEXT("Mismatched compiled table signature"),
	            Fixture.Registry.BindProvider(Fixture.TypeId(), TEXT("OtherABI"), Fixture.Caller),
	            API::EError::SignatureMismatch);
	return ExpectError(*this, TEXT("Matching signature still resolves"), Fixture.Enter(Fixture.Binding),
	                   API::EError::None);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnitWorldScopeTest, "Nelaric.TestSuite.Runtime.UnitTests.Editor.Registry.WorldScope",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnitWorldScopeTest::RunTest(const FString&)
{
	FTestRegistry Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	ExpectError(*this, TEXT("Duplicate live World scope"), Fixture.Registry.OpenWorldScope(&Fixture.World.Get()),
	            API::EError::InvalidArgument);
	ExpectError(*this, TEXT("Close World scope"), Fixture.Registry.CloseScope(Fixture.Scope), API::EError::None);
	ExpectError(*this, TEXT("Existing reference expires"), Fixture.Enter(Fixture.Binding), API::EError::BindingExpired);
	return ExpectError(*this, TEXT("Closed scope cannot issue callers"),
	                   Fixture.Registry.CreateCaller(Fixture.Scope, {}), API::EError::BindingExpired);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnitPlayerScopeTest,
                                 "Nelaric.TestSuite.Runtime.UnitTests.Editor.Registry.PlayerScope",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnitPlayerScopeTest::RunTest(const FString&)
{
	FTestRegistry Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	TStrongObjectPtr<ULocalPlayer> Player(NewObject<ULocalPlayer>(GEngine));
	API::FScope Scope;
	API::FCaller Caller;
	API::FObjectBinding Binding;
	if (!Take(*this, TEXT("Open Player scope"), Fixture.Registry.OpenPlayerScope(Player.Get(), Fixture.Scope), Scope) ||
	    !Take(*this, TEXT("Issue Player caller"), Fixture.Registry.CreateCaller(Scope, {}), Caller) ||
	    !Take(*this, TEXT("Bind parent World provider"),
	          Fixture.Registry.BindProvider(Fixture.TypeId(), Fixture.Signature, Caller), Binding))
	{
		return false;
	}
	ExpectError(*this, TEXT("Close parent World scope"), Fixture.Registry.CloseScope(Fixture.Scope), API::EError::None);
	return ExpectError(*this, TEXT("Player binding expires with the parent World"), Fixture.Enter(Binding),
	                   API::EError::BindingExpired);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnitCallerTest, "Nelaric.TestSuite.Runtime.UnitTests.Editor.Registry.Caller",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnitCallerTest::RunTest(const FString&)
{
	FTestRegistry Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	API::FCaller OtherCaller;
	API::FObjectBinding OtherBinding;
	if (!Take(*this, TEXT("Issue second caller"), Fixture.Registry.CreateCaller(Fixture.Scope, {}), OtherCaller) ||
	    !Take(*this, TEXT("Bind second caller"),
	          Fixture.Registry.BindProvider(Fixture.TypeId(), Fixture.Signature, OtherCaller), OtherBinding))
	{
		return false;
	}
	ExpectError(*this, TEXT("Revoke first caller"), Fixture.Registry.RevokeCaller(Fixture.Caller), API::EError::None);
	ExpectError(*this, TEXT("First caller's binding expired"), Fixture.Enter(Fixture.Binding),
	            API::EError::BindingExpired);
	return ExpectError(*this, TEXT("Second caller retains access"), Fixture.Enter(OtherBinding), API::EError::None);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnitPermissionTest, "Nelaric.TestSuite.Runtime.UnitTests.Editor.Registry.Permission",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnitPermissionTest::RunTest(const FString&)
{
	const FName Granted = TEXT("TestWrite");
	const FName Denied = TEXT("TestAdmin");
	FTestRegistry Fixture;
	if (!Fixture.Open(*this, {Granted}))
	{
		return false;
	}
	ExpectError(*this, TEXT("Granted capability permits entry"),
	            Fixture.Enter(Fixture.Binding, true, MakeArrayView(&Granted, 1)), API::EError::None);
	return ExpectError(*this, TEXT("A different capability is denied"),
	                   Fixture.Enter(Fixture.Binding, true, MakeArrayView(&Denied, 1)), API::EError::PermissionDenied);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnitObjectBindingTest,
                                 "Nelaric.TestSuite.Runtime.UnitTests.Editor.Registry.ObjectBinding",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnitObjectBindingTest::RunTest(const FString&)
{
	FTestRegistry Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	UObject* Bound = nullptr;
	if (!Take(*this, TEXT("Resolve exact registered instance"), Fixture.Enter(Fixture.Binding), Bound))
	{
		return false;
	}
	TestEqual(TEXT("Resolved instance identity"), Bound, Fixture.Object.Get());
	TStrongObjectPtr<UObject> Other(NewObject<UModTestObject>(GetTransientPackage()));
	API::FObjectBinding Projected;
	if (!Take(*this, TEXT("Project returned object"),
	          API::FHostAccess::ProjectObject(Fixture.Binding, Other.Get(), Fixture.TypeId(), Fixture.Signature, false),
	          Projected) ||
	    !Take(*this, TEXT("Enter returned object binding"), Fixture.Enter(Projected), Bound))
	{
		return false;
	}
	return TestEqual(TEXT("Projection binds the actual returned object"), Bound, Other.Get());
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnitReadOnlyBindingTest,
                                 "Nelaric.TestSuite.Runtime.UnitTests.Editor.Registry.ReadOnlyBinding",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnitReadOnlyBindingTest::RunTest(const FString&)
{
	FTestRegistry Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	API::FObjectBinding Payload;
	if (!Take(*this, TEXT("Project read-only payload"),
	          Fixture.Registry.BindPayload(Fixture.Caller, *Fixture.Object, Fixture.TypeId(), Fixture.Signature),
	          Payload))
	{
		return false;
	}
	ExpectError(*this, TEXT("Read permitted"), Fixture.Enter(Payload), API::EError::None);
	ExpectError(*this, TEXT("Mutation rejected"), Fixture.Enter(Payload, true), API::EError::ReadOnly);
	return ExpectError(*this, TEXT("Original binding retains write access"), Fixture.Enter(Fixture.Binding, true),
	                   API::EError::None);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnitBorrowedBindingTest,
                                 "Nelaric.TestSuite.Runtime.UnitTests.Editor.Registry.BorrowedBinding",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnitBorrowedBindingTest::RunTest(const FString&)
{
	FTestRegistry Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	TSharedPtr<const uint8> Lease = MakeShared<uint8>(1);
	API::FObjectBinding Borrowed;
	if (!Take(*this, TEXT("Create borrowed binding"), Fixture.Binding.Borrow(Lease), Borrowed))
	{
		return false;
	}
	ExpectError(*this, TEXT("Borrow valid during callback"), Fixture.Enter(Borrowed), API::EError::None);
	Lease.Reset();
	ExpectError(*this, TEXT("Saved borrow expires on callback exit"), Fixture.Enter(Borrowed),
	            API::EError::BindingExpired);
	return ExpectError(*this, TEXT("Underlying binding remains valid"), Fixture.Enter(Fixture.Binding),
	                   API::EError::None);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnitNativeContextTest,
                                 "Nelaric.TestSuite.Runtime.UnitTests.Editor.Native.NativeContext",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnitNativeContextTest::RunTest(const FString&)
{
	FTestRegistry Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	API::FNativeContext Context;
	if (!Take(*this, TEXT("Issue native context"), API::FNativeAccess::Open(Fixture.Registry, Fixture.Caller), Context))
	{
		return false;
	}
	TestTrue(TEXT("Nonzero distinct context and scope"),
	         Context.Context && Context.Scope && Context.Context != Context.Scope);
	ExpectError(*this, TEXT("Resolve scope provider"),
	            API::FNativeAccess::Resolve(Context.Context, Context.Scope, Fixture.TypeId(), Fixture.Signature),
	            API::EError::None);
	ExpectError(*this, TEXT("Close native context"), API::FNativeAccess::Close(Context.Context), API::EError::None);
	return ExpectError(*this, TEXT("Old native context is unusable"),
	                   API::FNativeAccess::Resolve(Context.Context, Context.Scope, Fixture.TypeId(), Fixture.Signature),
	                   API::EError::BindingExpired);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnitNativeObjectHandleTest,
                                 "Nelaric.TestSuite.Runtime.UnitTests.Editor.Native.NativeObjectHandle",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnitNativeObjectHandleTest::RunTest(const FString&)
{
	FTestRegistry Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	API::FNativeContext Context;
	uint64 Token = 0;
	uint64 Reused = 0;
	if (!Take(*this, TEXT("Open native context"), API::FNativeAccess::Open(Fixture.Registry, Fixture.Caller),
	          Context) ||
	    !Take(*this, TEXT("Publish object token"), API::FNativeAccess::Publish(Context.Context, Fixture.Binding),
	          Token) ||
	    !Take(*this, TEXT("Publish same binding"), API::FNativeAccess::Publish(Context.Context, Fixture.Binding),
	          Reused))
	{
		return false;
	}
	TestTrue(TEXT("Token is not the object address"),
	         Token != 0 && Token != reinterpret_cast<UPTRINT>(Fixture.Object.Get()));
	TestEqual(TEXT("Identical live projection reuses its token"), Reused, Token);
	API::FObjectBinding Resolved;
	UObject* Object = nullptr;
	if (!Take(*this, TEXT("Resolve the published token"),
	          API::FNativeAccess::ResolveObject(Context.Context, Token, Fixture.TypeId(), Fixture.Signature),
	          Resolved) ||
	    !Take(*this, TEXT("Enter the object's binding"), Fixture.Enter(Resolved), Object))
	{
		return false;
	}
	TestEqual(TEXT("Token resolves to the issued object"), Object, Fixture.Object.Get());
	ExpectError(*this, TEXT("Release object token"), API::FNativeAccess::Release(Context.Context, Token),
	            API::EError::None);
	ExpectError(*this, TEXT("Released handle does not resolve"),
	            API::FNativeAccess::ResolveObject(Context.Context, Token, Fixture.TypeId(), Fixture.Signature),
	            API::EError::NotRegistered);
	return ExpectError(*this, TEXT("Release leaves UObject binding intact"), Fixture.Enter(Fixture.Binding),
	                   API::EError::None);
}

} // namespace Mod::Tests

#endif
