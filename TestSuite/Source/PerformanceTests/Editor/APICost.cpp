// Copyright (c) 2026 Nelaric Contributors
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS && !MOD_API_BOOTSTRAP && __has_include("ModTestActor.h")
#include "../../Infrastructure/Fixtures/Measurements.h"
#include "../../Infrastructure/Fixtures/Actor.h"

namespace Mod::Tests
{
IMPLEMENT_COMPLEX_AUTOMATION_TEST(FPerformanceTestsAPIHostCases, "Nelaric.TestSuite.Host.PerformanceTests.Editor.API",
                                  EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
void FPerformanceTestsAPIHostCases::GetTests(TArray<FString>& Names, TArray<FString>& Commands) const
{
	for (const TCHAR* Name : {TEXT("DirectAPIOverhead"), TEXT("NativeABIOverhead")})
	{
		Names.Add(Name);
		Commands.Add(Name);
	}
}
bool FPerformanceTestsAPIHostCases::RunTest(const FString& Case)
{

	FActorFixture F;
	FNativeActor N;
	if (!F.Open(*this) || !N.Open(*this, F))
		return false;
	auto B = F.View();
	if (!B.IsSuccess())
		return false;
	constexpr int32 Count = 4096;
	const bool Native = Case == TEXT("NativeABIOverhead");
	return MeasurePair(
	    *this, Case, Count,
	    [&](int32)
	    {
		    if (Native)
		    {
			    int32 V = 0;
			    return N.Table.A_55427dfbcf82c1d4(N.Caller.Native.Context, N.Caller.Object, &V) == MOD_ERROR_NONE ? V
			                                                                                                      : -1;
		    }
		    auto R = B.GetValue().GetValue();
		    return R.IsSuccess() ? R.GetValue() : -1;
	    },
	    [&](int32) { return F.Actor->GetValue(); }, Count * 100);
}
} // namespace Mod::Tests
#endif
