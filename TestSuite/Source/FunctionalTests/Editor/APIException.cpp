// Copyright (c) 2026 Nelaric Contributors
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS && !MOD_API_BOOTSTRAP && __has_include("ModTestActor.h")
#include "../../Infrastructure/Fixtures/Actor.h"

namespace Mod::Tests
{
IMPLEMENT_COMPLEX_AUTOMATION_TEST(FFunctionalTestsAPIHostCases, "Nelaric.TestSuite.Host.FunctionalTests.Editor.API",
                                  EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
void FFunctionalTestsAPIHostCases::GetTests(TArray<FString>& Names, TArray<FString>& Commands) const
{
	for (const TCHAR* Name : {TEXT("APIException")})
	{
		Names.Add(Name);
		Commands.Add(Name);
	}
}
bool FFunctionalTestsAPIHostCases::RunTest(const FString& Case)
{

	FActorFixture F;
	FNativeActor N;
	if (!F.Open<AModTestDerivedActor>(*this) || !N.Open(*this, F))
		return false;
	int32 Out = 912;
	const auto Compute = N.Table.A_8a191e4ced4623d2;
	if (!TestTrue(TEXT("Generated virtual method slot"), Compute != nullptr))
		return false;
	TestEqual(TEXT("Exception at the host boundary maps to InternalError"),
	          Compute(N.Caller.Native.Context, N.Caller.Object, MIN_int32, &Out), MOD_ERROR_INTERNALERROR);
	TestEqual(TEXT("Failed native output is cleared"), Out, 0);
	TestEqual(TEXT("Same caller can invoke the provider after the failure"),
	          Compute(N.Caller.Native.Context, N.Caller.Object, 5, &Out), MOD_ERROR_NONE);
	return TestEqual(TEXT("Derived implementation still works"), Out, 110);
}
} // namespace Mod::Tests
#endif
