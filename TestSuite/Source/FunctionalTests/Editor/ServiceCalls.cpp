// Copyright (c) 2026 Nelaric Contributors
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS && !MOD_API_BOOTSTRAP && __has_include("ModTestActor.h")
#include "../../Infrastructure/Fixtures/Actor.h"

namespace Mod::Tests
{
IMPLEMENT_COMPLEX_AUTOMATION_TEST(FFunctionalTestsServiceHostCases,
                                  "Nelaric.TestSuite.Host.FunctionalTests.Editor.Service",
                                  EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
void FFunctionalTestsServiceHostCases::GetTests(TArray<FString>& Names, TArray<FString>& Commands) const
{
	for (const TCHAR* Name : {TEXT("ServiceInvocation"), TEXT("ServicePermission")})
	{
		Names.Add(Name);
		Commands.Add(Name);
	}
}
bool FFunctionalTestsServiceHostCases::RunTest(const FString& Case)
{

	FActorFixture F;
	if (!F.Open(*this))
		return false;
	auto& R = *F.Host->GetRegistry();
	const FName Id(TEXT("testsuite.score"));
	auto* Other = F.World.Get().SpawnActor<AModTestActor>();
	if (!TestNotNull(TEXT("Distinct service receiver"), Other))
		return false;
	Other->DispatchBeginPlay();
	API::FCaller Guest;
	if (!Take(*this, TEXT("Issue unprivileged caller"), R.CreateCaller(F.Scope, {}), Guest))
		return false;
	const int32 Count = Case == TEXT("ServiceChurn") ? 1000 : 1;
	for (int32 I = 0; I < Count; ++I)
	{
		API::FRegistration Lease;
		if (!Take(*this, TEXT("Register current service"),
		          R.RegisterService(Id, FFixtureTraits::TypeId(), FFixtureTraits::Signature, F.Scope, Other), Lease))
			return false;
		auto Bind = [&](const auto& C)
		{ return R.BindService(Id, FFixtureTraits::TypeId(), FFixtureTraits::Signature, C); };
		auto B = Bind(F.Caller);
		if (!B.IsSuccess())
			return TestTrue(TEXT("Acquire actual service"), false);
		auto V = API::FViewFactory::Make<AModTestActor>(B.GetValue());
		if (Case == TEXT("ServicePermission"))
		{
			auto G = Bind(Guest);
			if (!G.IsSuccess())
				return TestTrue(TEXT("Bind read-only consumer"), false);
			auto Reader = API::FViewFactory::Make<AModTestActor>(G.GetValue());
			ExpectError(*this, TEXT("Access controlled at service call"), Reader.Increase(20),
			            API::EError::PermissionDenied);
			TestEqual(TEXT("Refused service did not write"), Other->GetValue(), 100);
			ExpectError(*this, TEXT("Unprivileged read"), Reader.GetValue(), API::EError::None);
		}
		const auto Value = V.Increase(1);
		if (!Value.IsSuccess() || Value.GetValue() != 101 + I || Other->GetValue() != 101 + I)
			return TestTrue(TEXT("Named service invoked its own provider"), false);
		Lease.Reset();
		if (V.GetValue().GetError() != API::EError::BindingExpired ||
		    Bind(F.Caller).GetError() != API::EError::NotRegistered)
			return TestTrue(TEXT("Old service and registration both close"), false);
	}
	return TestEqual(TEXT("Default provider is independent"), F.Actor->GetValue(), 100);
}
} // namespace Mod::Tests
#endif
