// Copyright (c) 2026 Nelaric Contributors
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS && !MOD_API_BOOTSTRAP &&                                                  \
    __has_include("ModTestActor.h") && __has_include("UnitTests.modviews.h")

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "ModAPIHostSubsystem.h"
#include "ModTestActor.h"
#include "ModTestRegistry.h"
#include "UnitTests.modabi.h"
#include "UnitTests.moderrors.h"
#include "UnitTests.modviews.h"

namespace Mod::Tests
{
namespace
{
using FActorTraits = API::TBindingTraits<AModTestActor>;

struct FGeneratedActor
{
	FTestWorld World{true};
	UModAPIHostSubsystem* Host = nullptr;
	AModTestActor* Actor = nullptr;
	API::FScope Scope;
	API::FRegistration Provider;
	API::FCaller Caller;

	template <class T = AModTestActor>
	bool Open(FAutomationTestBase& Test, TSet<FName> Permissions = {FName(TEXT("TestWrite"))})
	{
		Host = World.GetGameInstance()->GetSubsystem<UModAPIHostSubsystem>();
		Actor = World.Get().SpawnActor<T>();
		if (!Test.TestNotNull(TEXT("Native host subsystem"), Host) ||
		    !Test.TestNotNull(TEXT("Spawn exported Actor"), Actor))
		{
			return false;
		}
		Actor->DispatchBeginPlay();
		return Take(Test, TEXT("Find World scope"), Host->FindOrOpenWorldScope(&World.Get()), Scope) &&
		       Take(Test, TEXT("Register real Actor provider"),
		            Host->RegisterWorldProvider(FActorTraits::TypeId(), Actor), Provider) &&
		       Take(Test, TEXT("Issue authorized caller"),
		            Host->GetRegistry()->CreateCaller(Scope, MoveTemp(Permissions)), Caller);
	}

	auto View()
	{
		return API::BindView<AModTestActor>(*Host->GetRegistry(), Caller);
	}
};
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFunctionalAPIInvocationTest,
                                 "Nelaric.TestSuite.Host.FunctionalTests.Editor.API.APIInvocation",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFunctionalAPIInvocationTest::RunTest(const FString&)
{
	FGeneratedActor Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	auto Bound = Fixture.View();
	if (!ExpectError(*this, TEXT("Bind generated Actor view"), Bound, API::EError::None))
	{
		return false;
	}
	auto& View = Bound.GetValue();
	int32 Value = 0;
	if (!Take(*this, TEXT("Call generated Increase bridge"), View.Increase(12), Value))
	{
		return false;
	}
	TestEqual(TEXT("Bridge result"), Value, 112);
	return TestEqual(TEXT("Host business state changed"), Fixture.Actor->GetValue(), 112);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFunctionalAPIParametersTest,
                                 "Nelaric.TestSuite.Host.FunctionalTests.Editor.API.APIParameters",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFunctionalAPIParametersTest::RunTest(const FString&)
{
	FGeneratedActor Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	auto Bound = Fixture.View();
	if (!ExpectError(*this, TEXT("Bind generated Actor view"), Bound, API::EError::None))
	{
		return false;
	}
	auto& View = Bound.GetValue();
	int32 Value = 0;
	for (const int32 Delta : {17, -27})
	{
		if (!Take(*this, TEXT("Pass signed input through generated bridge"), View.Increase(Delta), Value))
		{
			return false;
		}
	}
	return TestEqual(TEXT("Both signed deltas executed"), Fixture.Actor->GetValue(), 90);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFunctionalAPIReturnValueTest,
                                 "Nelaric.TestSuite.Host.FunctionalTests.Editor.API.APIReturnValue",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFunctionalAPIReturnValueTest::RunTest(const FString&)
{
	FGeneratedActor Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	auto Bound = Fixture.View();
	if (!ExpectError(*this, TEXT("Bind generated Actor view"), Bound, API::EError::None))
	{
		return false;
	}
	auto& View = Bound.GetValue();
	int32 Value = 0;
	if (!Take(*this, TEXT("Generated const query"), View.Compute(9), Value))
	{
		return false;
	}
	TestEqual(TEXT("Computed scalar result"), Value, 109);
	return TestEqual(TEXT("Read preserves business state"), Fixture.Actor->GetValue(), 100);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFunctionalAPIVoidReturnTest,
                                 "Nelaric.TestSuite.Host.FunctionalTests.Editor.API.APIVoidReturn",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFunctionalAPIVoidReturnTest::RunTest(const FString&)
{
	FGeneratedActor Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	auto Bound = Fixture.View();
	if (!ExpectError(*this, TEXT("Bind generated Actor view"), Bound, API::EError::None))
	{
		return false;
	}
	auto& View = Bound.GetValue();
	ExpectError(*this, TEXT("Generated void call succeeds"), View.ResetValue(81), API::EError::None);
	return TestEqual(TEXT("Void call committed its object state"), Fixture.Actor->GetValue(), 81);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFunctionalAPIBusinessErrorTest,
                                 "Nelaric.TestSuite.Host.FunctionalTests.Editor.API.APIBusinessError",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFunctionalAPIBusinessErrorTest::RunTest(const FString&)
{
	FGeneratedActor Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	API::FWorldCaller Caller;
	if (!Take(*this, TEXT("Issue native caller"),
	          Fixture.Host->OpenWorldCaller(&Fixture.World.Get(), FActorTraits::TypeId(), FActorTraits::Signature,
	                                        {FName(TEXT("TestWrite"))}),
	          Caller))
	{
		return false;
	}
	const auto Query = reinterpret_cast<decltype(&UMF_UnitTests_Common_GetHostAPIV1)>(
	    API::FNativeAccess::FindHostQuery(TEXT("Common"), TEXT("UMF_UnitTests_Common_GetHostAPIV1")));
	if (!TestTrue(TEXT("Resolve the actual generated native calling table"), Query != nullptr))
	{
		return false;
	}
	UMF_UnitTests_Common_FHostAPIV1 Table{};
	if (!TestEqual(TEXT("Query the matching ABI"),
	               Query(UE_UMF_UNITTESTS_ABI_VERSION, sizeof(Table), UE_UMF_UNITTESTS_ABI_HASH, &Table),
	               MOD_ERROR_NONE) ||
	    !TestTrue(TEXT("Generated ApplyPositive slot"), Table.A_3e932ab7baa343f4 != nullptr))
	{
		return false;
	}
	int32 Output = 111;
	TestEqual(TEXT("Business failure maps to the declared code"),
	          Table.A_3e932ab7baa343f4(Caller.Native.Context, Caller.Object, -4, &Output), MOD_ERROR_TEST_NONPOSITIVE);
	TestEqual(TEXT("Failed output is cleared"), Output, 0);
	TestEqual(TEXT("Failure does not commit a business change"), Fixture.Actor->GetValue(), 100);
	TestEqual(TEXT("Positive input succeeds"),
	          Table.A_3e932ab7baa343f4(Caller.Native.Context, Caller.Object, 12, &Output), MOD_ERROR_NONE);
	TestEqual(TEXT("Native output value"), Output, 112);
	TestEqual(TEXT("Actual committed Actor state"), Fixture.Actor->GetValue(), 112);
	auto Bound = Fixture.View();
	if (!ExpectError(*this, TEXT("Bind actor for the success control"), Bound, API::EError::None) ||
	    !ExpectError(*this, TEXT("Start below zero"), Bound.GetValue().ResetValue(-2), API::EError::None))
	{
		return false;
	}
	Output = 111;
	TestEqual(TEXT("A successful calculation may also return minus one"),
	          Table.A_3e932ab7baa343f4(Caller.Native.Context, Caller.Object, 1, &Output), MOD_ERROR_NONE);
	TestEqual(TEXT("Successful signed output is preserved"), Output, -1);
	return TestEqual(TEXT("Successful change was committed"), Fixture.Actor->GetValue(), -1);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFunctionalAPIObjectParameterTest,
                                 "Nelaric.TestSuite.Host.FunctionalTests.Editor.API.APIObjectParameter",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFunctionalAPIObjectParameterTest::RunTest(const FString&)
{
	FGeneratedActor Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	auto Bound = Fixture.View();
	if (!ExpectError(*this, TEXT("Bind generated Actor view"), Bound, API::EError::None))
	{
		return false;
	}
	auto& View = Bound.GetValue();
	auto* Other = Fixture.World.Get().SpawnActor<AModTestActor>();
	if (!TestNotNull(TEXT("Second Actor in the same World"), Other))
	{
		return false;
	}
	Other->DispatchBeginPlay();
	if (!ExpectError(*this, TEXT("Give the receiver a different value"), View.ResetValue(37), API::EError::None))
	{
		return false;
	}
	int32 Value = 0;
	if (!Take(*this, TEXT("Use a real UObject argument"), View.ReadOther(Other), Value))
	{
		return false;
	}
	TestEqual(TEXT("The business method read the second object"), Value, 100);
	if (!Take(*this, TEXT("Change the argument to the receiver"), View.ReadOther(Fixture.Actor), Value))
	{
		return false;
	}
	TestEqual(TEXT("The business method follows the supplied object"), Value, 37);
	FTestWorld Unrelated;
	const auto* Foreign = Unrelated.Get().SpawnActor<AModTestActor>();
	if (!TestNotNull(TEXT("Actor in another World"), Foreign))
	{
		return false;
	}
	return ExpectError(*this, TEXT("Reject an object from another World"), View.ReadOther(Foreign),
	                   API::EError::ScopeMismatch);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFunctionalAPIObjectReturnTest,
                                 "Nelaric.TestSuite.Host.FunctionalTests.Editor.API.APIObjectReturn",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFunctionalAPIObjectReturnTest::RunTest(const FString&)
{
	FGeneratedActor Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	auto Bound = Fixture.View();
	if (!ExpectError(*this, TEXT("Bind generated Actor view"), Bound, API::EError::None))
	{
		return false;
	}
	auto& View = Bound.GetValue();
	auto Returned = View.GetSelf();
	if (!ExpectError(*this, TEXT("Return a projected object view"), Returned, API::EError::None))
	{
		return false;
	}
	int32 Value = 0;
	if (!Take(*this, TEXT("Call the returned view"), Returned.GetValue().Increase(4), Value))
	{
		return false;
	}
	TestEqual(TEXT("Returned view reads actual business result"), Value, 104);
	Fixture.Provider.Reset();
	ExpectError(*this, TEXT("Direct view expires when the provider is revoked"), View.GetValue(),
	            API::EError::BindingExpired);
	TestEqual(TEXT("Provider revocation leaves the Actor alive"), Fixture.Actor->GetValue(), 104);
	return ExpectError(*this, TEXT("Returned view expires with its provider"), Returned.GetValue().GetValue(),
	                   API::EError::BindingExpired);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFunctionalAPIInheritanceTest,
                                 "Nelaric.TestSuite.Host.FunctionalTests.Editor.API.APIInheritance",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFunctionalAPIInheritanceTest::RunTest(const FString&)
{
	FGeneratedActor Fixture;
	if (!Fixture.Open<AModTestDerivedActor>(*this))
	{
		return false;
	}
	const auto Bound = Fixture.View();
	int32 Value = 0;
	if (!ExpectError(*this, TEXT("Bind derived Actor as the exported base type"), Bound, API::EError::None) ||
	    !Take(*this, TEXT("Call generated virtual member"), Bound.GetValue().Compute(7), Value))
	{
		return false;
	}
	return TestEqual(TEXT("Virtual dispatch selects the derived implementation"), Value, 114);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFunctionalAPIPermissionTest,
                                 "Nelaric.TestSuite.Host.FunctionalTests.Editor.API.APIPermission",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFunctionalAPIPermissionTest::RunTest(const FString&)
{
	FGeneratedActor Fixture;
	if (!Fixture.Open(*this, {}))
	{
		return false;
	}
	auto Bound = Fixture.View();
	if (!ExpectError(*this, TEXT("Bind a caller without TestWrite"), Bound, API::EError::None))
	{
		return false;
	}
	ExpectError(*this, TEXT("Generated RequirePermission check"), Bound.GetValue().Increase(5),
	            API::EError::PermissionDenied);
	TestEqual(TEXT("Unauthorized operation made no change"), Fixture.Actor->GetValue(), 100);
	return ExpectError(*this, TEXT("Nonprivileged read remains available"), Bound.GetValue().GetValue(),
	                   API::EError::None);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFunctionalAPIReadOnlyTest,
                                 "Nelaric.TestSuite.Host.FunctionalTests.Editor.API.APIReadOnly",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFunctionalAPIReadOnlyTest::RunTest(const FString&)
{
	FGeneratedActor Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	API::FObjectBinding Binding;
	if (!Take(*this, TEXT("Bind readonly projection of actual exported Actor"),
	          Fixture.Host->GetRegistry()->BindPayload(Fixture.Caller, *Fixture.Actor, FActorTraits::TypeId(),
	                                                   FActorTraits::Signature),
	          Binding))
	{
		return false;
	}
	auto View = API::FViewFactory::Make<AModTestActor>(MoveTemp(Binding));
	ExpectError(*this, TEXT("Read of a readonly projection succeeds"), View.GetValue(), API::EError::None);
	ExpectError(*this, TEXT("Generated write rejects a readonly binding"), View.Increase(5), API::EError::ReadOnly);
	return TestEqual(TEXT("Host Actor remains unchanged after denial"), Fixture.Actor->GetValue(), 100);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFunctionalAPICompatibleNamesTest,
                                 "Nelaric.TestSuite.Host.FunctionalTests.Editor.API.APICompatibleNames",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFunctionalAPICompatibleNamesTest::RunTest(const FString&)
{
	FGeneratedActor Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	auto Bound = Fixture.View();
	if (!ExpectError(*this, TEXT("Bind generated Actor view"), Bound, API::EError::None))
	{
		return false;
	}
	auto& View = Bound.GetValue();
	int32 Old = 0;
	int32 New = 0;
	if (!Take(*this, TEXT("Former API name invokes the original implementation"), View.AddValue(5), Old) ||
	    !Take(*this, TEXT("Current name invokes the same implementation"), View.Increase(5), New))
	{
		return false;
	}
	TestEqual(TEXT("Former name business result"), Old, 105);
	return TestEqual(TEXT("Both entries affect the same business state"), New, 110);
}

} // namespace Mod::Tests

#endif
