// Copyright (c) 2026 Nelaric Contributors
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "ModLoader.h"
#include "ModTestRegistry.h"
#include "ModTestSave.h"

namespace Mod::Tests
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStressRegistryMassRegistrationTest,
                                 "Nelaric.TestSuite.Runtime.StressTests.Editor.Registry.RegistryMassRegistration",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FStressRegistryMassRegistrationTest::RunTest(const FString&)
{
	FTestRegistry Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	constexpr int32 Count = 1000;
	TArray<API::FRegistration> Types;
	Types.Reserve(Count);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const FName Id(*FString::Printf(TEXT("counted-type.%d"), Index));
		API::FRegistration Type;
		if (!Take(*this, TEXT("Register unique type"), Fixture.Registry.RegisterType(Fixture.Describe(Id)), Type) ||
		    !TestTrue(TEXT("Each type is registered"), Fixture.Registry.HasServiceType(Id, Fixture.Signature)))
		{
			return false;
		}
		Types.Add(MoveTemp(Type));
	}
	TestEqual(TEXT("All successful registrations retained"), Types.Num(), Count);
	Types.Reset();
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const FName Id(*FString::Printf(TEXT("counted-type.%d"), Index));
		if (!TestFalse(TEXT("Destroyed registration is inaccessible"),
		               Fixture.Registry.HasServiceType(Id, Fixture.Signature)))
		{
			return false;
		}
	}
	return ExpectError(*this, TEXT("Initial type survived unrelated churn"), Fixture.Enter(Fixture.Binding),
	                   API::EError::None);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStressCallerChurnTest,
                                 "Nelaric.TestSuite.Runtime.StressTests.Editor.Registry.CallerChurn",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FStressCallerChurnTest::RunTest(const FString&)
{
	FTestRegistry Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	for (int32 Index = 0; Index < 1000; ++Index)
	{
		API::FCaller Caller;
		API::FObjectBinding Binding;
		if (!Take(*this, TEXT("Issue new caller"), Fixture.Registry.CreateCaller(Fixture.Scope, {}), Caller) ||
		    !Take(*this, TEXT("Bind new caller"),
		          Fixture.Registry.BindProvider(Fixture.TypeId(), Fixture.Signature, Caller), Binding))
		{
			return false;
		}
		UObject* Target = nullptr;
		if (!Take(*this, TEXT("Execute real call-entry validation"), Fixture.Enter(Binding), Target) ||
		    !TestEqual(TEXT("Caller bound to actual provider"), Target, Fixture.Object.Get()) ||
		    !ExpectError(*this, TEXT("Revoke caller"), Fixture.Registry.RevokeCaller(Caller), API::EError::None) ||
		    !ExpectError(*this, TEXT("Caller view is no longer usable"), Fixture.Enter(Binding),
		                 API::EError::BindingExpired))
		{
			return false;
		}
	}
	return ExpectError(*this, TEXT("Independent long-lived caller remains bound"), Fixture.Enter(Fixture.Binding),
	                   API::EError::None);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStressBindingChurnTest,
                                 "Nelaric.TestSuite.Runtime.StressTests.Editor.Registry.BindingChurn",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FStressBindingChurnTest::RunTest(const FString&)
{
	FTestRegistry Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	for (int32 Index = 0; Index < 10000; ++Index)
	{
		TSharedPtr<const uint8> Lease = MakeShared<uint8>(0);
		API::FObjectBinding Borrow;
		UObject* Target = nullptr;
		if (!Take(*this, TEXT("Issue a borrowed binding"), Fixture.Binding.Borrow(Lease), Borrow) ||
		    !Take(*this, TEXT("Enter valid borrowed binding"), Fixture.Enter(Borrow), Target) ||
		    !TestEqual(TEXT("Correct object for each borrow"), Target, Fixture.Object.Get()))
		{
			return false;
		}
		Lease.Reset();
		if (!ExpectError(*this, TEXT("Expired borrow releases access"), Fixture.Enter(Borrow),
		                 API::EError::BindingExpired))
		{
			return false;
		}
	}
	return ExpectError(*this, TEXT("Retain one original valid binding"), Fixture.Enter(Fixture.Binding),
	                   API::EError::None);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStressNativeHandleChurnTest,
                                 "Nelaric.TestSuite.Runtime.StressTests.Editor.Native.NativeHandleChurn",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FStressNativeHandleChurnTest::RunTest(const FString&)
{
	FTestRegistry Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	API::FNativeContext Context;
	if (!Take(*this, TEXT("Issue context"), API::FNativeAccess::Open(Fixture.Registry, Fixture.Caller), Context))
	{
		return false;
	}
	TSet<uint64> Published;
	for (int32 Index = 0; Index < 10000; ++Index)
	{
		uint64 Token = 0;
		API::FObjectBinding Binding;
		UObject* Target = nullptr;
		if (!Take(*this, TEXT("Publish native handle"), API::FNativeAccess::Publish(Context.Context, Fixture.Binding),
		          Token) ||
		    !TestTrue(TEXT("Opaque handle is unique across releases"), Token && !Published.Contains(Token)) ||
		    !Take(*this, TEXT("Resolve native handle"),
		          API::FNativeAccess::ResolveObject(Context.Context, Token, Fixture.TypeId(), Fixture.Signature),
		          Binding) ||
		    !Take(*this, TEXT("Resolve object"), Fixture.Enter(Binding), Target) ||
		    !TestEqual(TEXT("Actual target object"), Target, Fixture.Object.Get()) ||
		    !ExpectError(*this, TEXT("Release issued handle"), API::FNativeAccess::Release(Context.Context, Token),
		                 API::EError::None) ||
		    !ExpectError(*this, TEXT("Released token cannot be resolved"),
		                 API::FNativeAccess::ResolveObject(Context.Context, Token, Fixture.TypeId(), Fixture.Signature),
		                 API::EError::NotRegistered))
		{
			return false;
		}
		Published.Add(Token);
	}
	TestEqual(TEXT("All requested tokens were exercised"), Published.Num(), 10000);
	ExpectError(*this, TEXT("Close the context"), API::FNativeAccess::Close(Context.Context), API::EError::None);
	return ExpectError(*this, TEXT("The old context also expired"), API::FNativeAccess::Close(Context.Context),
	                   API::EError::BindingExpired);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStressWorldChurnTest,
                                 "Nelaric.TestSuite.Runtime.StressTests.Editor.Lifecycle.WorldChurn",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FStressWorldChurnTest::RunTest(const FString&)
{
	for (int32 Index = 0; Index < 50; ++Index)
	{
		FTestRegistry Fixture;
		if (!Fixture.Open(*this))
		{
			return false;
		}
		ExpectError(*this, TEXT("World scope admits the provider"), Fixture.Enter(Fixture.Binding), API::EError::None);
		if (!ExpectError(*this, TEXT("Release scope"), Fixture.Registry.CloseScope(Fixture.Scope), API::EError::None))
		{
			return false;
		}
		Fixture.World.Close();
		if (!ExpectError(*this, TEXT("Released World view is unusable"), Fixture.Enter(Fixture.Binding),
		                 API::EError::BindingExpired))
		{
			return false;
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStressLargeDependencyGraphTest,
                                 "Nelaric.TestSuite.Runtime.StressTests.Editor.Packages.LargeDependencyGraph",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FStressLargeDependencyGraphTest::RunTest(const FString&)
{
	constexpr int32 Count = 1000;
	TArray<Loader::FMountedPackage> Packages;
	Packages.SetNum(Count);
	TArray<const Loader::FMountedPackage*> Input;
	Input.Reserve(Count);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		auto& Package = Packages[Index];
		Package.ModId = FString::Printf(TEXT("mod-%04d"), Index);
		Package.Version = TEXT("1.0.0");
		if (Index)
		{
			Package.Extensions.Mods.Add({Packages[Index - 1].ModId, {}, true});
		}
		Input.Add(&Packages[Count - 1 - Index]);
	}
	TArray<int32> Order;
	FString Error;
	if (!TestTrue(TEXT("Resolve large dependency chain"), Loader::ResolvePackageOrder(Input, {}, Order, Error)) ||
	    !TestEqual(TEXT("Every package selected"), Order.Num(), Count))
	{
		AddError(Error);
		return false;
	}
	for (int32 Index = 0; Index < Count; ++Index)
	{
		if (!TestEqual(TEXT("Each exact dependency precedes its consumer"), Input[Order[Index]]->ModId,
		               Packages[Index].ModId))
		{
			return false;
		}
	}
	Input.Pop();
	TestFalse(TEXT("Remove the base dependency"), Loader::ResolvePackageOrder(Input, {}, Order, Error));
	TestTrue(TEXT("Failure identifies the deleted dependency"),
	         Error.Contains(TEXT("missing or incompatible dependency mod-0000")));
	return TestTrue(TEXT("Rejected plan does not retain stale indices"), Order.IsEmpty());
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStressSaveMassRecordsTest,
                                 "Nelaric.TestSuite.Runtime.StressTests.Editor.Save.SaveMassRecords",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FStressSaveMassRecordsTest::RunTest(const FString&)
{
	FTestSaveFile File;
	auto Original = SaveSnapshot();
	constexpr int32 Count = 1000;
	for (int32 Index = 0; Index < Count; ++Index)
	{
		Original.References.Add({{}, {}, FString::Printf(TEXT("object-%04d"), Index)});
	}
	Extension::FModSaveSnapshot Loaded;
	FString Error;
	if (!Extension::FModExtensionSave::WriteNewFile(File.Path, Original, Error) ||
	    !Extension::FModExtensionSave::ReadFile(File.Path, Loaded, Error) ||
	    !TestEqual(TEXT("Round trip every reference"), Loaded.References.Num(), Count))
	{
		AddError(Error);
		return false;
	}
	for (int32 Index = 0; Index < Count; ++Index)
	{
		if (!TestEqual(TEXT("Stable record identity"), Loaded.References[Index].Id, Original.References[Index].Id))
		{
			return false;
		}
	}
	return TestTrue(TEXT("Round trip base payload as well"), Loaded.GameData == Original.GameData);
}

} // namespace Mod::Tests

#endif
