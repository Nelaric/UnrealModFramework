// Copyright (c) 2026 Nelaric Contributors
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS && !MOD_API_BOOTSTRAP && __has_include("ModTestActor.h")
#include "../../Infrastructure/Fixtures/Measurements.h"
#include "../../Infrastructure/Fixtures/Dispatch.h"

namespace Mod::Tests
{
IMPLEMENT_COMPLEX_AUTOMATION_TEST(FPerformanceTestsEventHostCases,
                                  "Nelaric.TestSuite.Host.PerformanceTests.Editor.Event",
                                  EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
void FPerformanceTestsEventHostCases::GetTests(TArray<FString>& Names, TArray<FString>& Commands) const
{
	for (const TCHAR* Name : {TEXT("PayloadCopyOverhead")})
	{
		Names.Add(Name);
		Commands.Add(Name);
	}
}
bool FPerformanceTestsEventHostCases::RunTest(const FString& Case)
{

	FModTestPayload S;
	S.Amount = 4;
	constexpr int32 N = 2048;
	return MeasurePair(
	    *this, Case, N,
	    [&](int32 I)
	    {
		    S.Count = I;
		    auto P = Extension::FPayload::FromStruct(S);
		    const auto* V = P.GetStruct().GetPtr<FModTestPayload>();
		    return V ? V->Count + int32(V->Amount) : -1;
	    },
	    [&](int32 I)
	    {
		    S.Count = I;
		    FInstancedStruct V = FInstancedStruct::Make<FModTestPayload>(S);
		    const auto& Value = V.Get<FModTestPayload>();
		    return Value.Count + int32(Value.Amount);
	    },
	    int64(N) * (N - 1) / 2 + 4 * N);
}
} // namespace Mod::Tests
#endif
