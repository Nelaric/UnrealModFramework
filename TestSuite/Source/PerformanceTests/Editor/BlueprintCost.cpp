// Copyright (c) 2026 Nelaric Contributors
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS && !MOD_API_BOOTSTRAP && __has_include("ModTestBlueprintProbeReady.h")
#include "../../Infrastructure/Fixtures/Blueprint.h"
#include "../../Infrastructure/Fixtures/Measurements.h"

namespace Mod::Tests
{
IMPLEMENT_COMPLEX_AUTOMATION_TEST(FPerformanceTestsAPIBlueprintCases,
                                  "Nelaric.TestSuite.Blueprint.PerformanceTests.Editor.API",
                                  EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
void FPerformanceTestsAPIBlueprintCases::GetTests(TArray<FString>& Names, TArray<FString>& Commands) const
{
	for (const TCHAR* Name : {TEXT("BlueprintAPIOverhead")})
	{
		Names.Add(Name);
		Commands.Add(Name);
	}
}
bool FPerformanceTestsAPIBlueprintCases::RunTest(const FString& Case)
{

	FBlueprintFixture B;
	if (!B.Open(*this))
		return false;
	constexpr int32 N = 2048;
	return MeasurePair(
	    *this, Case, N,
	    [&](int32 I)
	    {
		    int32 Out = 0;
		    return B.Table.A_0261ac9636eb3b12(B.Caller.Native.Context, B.Caller.Object, I, &Out) == MOD_ERROR_NONE ? Out
		                                                                                                           : -1;
	    },
	    [&](int32 I) { return B.Object->Evaluate(I); }, int64(N) * (N - 1) / 2);
}
} // namespace Mod::Tests
#endif
