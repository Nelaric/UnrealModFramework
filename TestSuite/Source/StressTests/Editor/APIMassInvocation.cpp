// Copyright (c) 2026 Nelaric Contributors
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS && !MOD_API_BOOTSTRAP && __has_include("ModTestActor.h")
#include "../../Infrastructure/Fixtures/Actor.h"

namespace Mod::Tests
{
IMPLEMENT_COMPLEX_AUTOMATION_TEST(FStressTestsAPIHostCases, "Nelaric.TestSuite.Host.StressTests.Editor.API",
                                  EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
void FStressTestsAPIHostCases::GetTests(TArray<FString>& Names, TArray<FString>& Commands) const
{
	for (const TCHAR* Name : {TEXT("APIMassInvocation")})
	{
		Names.Add(Name);
		Commands.Add(Name);
	}
}
bool FStressTestsAPIHostCases::RunTest(const FString& Case)
{

	FActorFixture F;
	if (!F.Open(*this))
		return false;
	auto V = F.View();
	if (!V.IsSuccess())
		return TestTrue(TEXT("Bind actor view"), false);
	for (int32 I = 1; I <= 100000; ++I)
	{
		const auto R = V.GetValue().Increase(1);
		if (!R.IsSuccess() || R.GetValue() != 100 + I)
		{
			AddError(FString::Printf(TEXT("Incorrect call %d"), I));
			return false;
		}
	}
	return TestEqual(TEXT("100000 committed calls"), F.Actor->GetValue(), 100100);
}
} // namespace Mod::Tests
#endif
