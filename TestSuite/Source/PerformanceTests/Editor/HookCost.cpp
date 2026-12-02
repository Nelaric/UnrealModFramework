// Copyright (c) 2026 Nelaric Contributors
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS && !MOD_API_BOOTSTRAP && __has_include("ModTestActor.h")
#include "../../Infrastructure/Fixtures/Measurements.h"
#include "../../Infrastructure/Fixtures/Dispatch.h"

namespace Mod::Tests
{
IMPLEMENT_COMPLEX_AUTOMATION_TEST(FPerformanceTestsHookHostCases, "Nelaric.TestSuite.Host.PerformanceTests.Editor.Hook",
                                  EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
void FPerformanceTestsHookHostCases::GetTests(TArray<FString>& Names, TArray<FString>& Commands) const
{
	for (const TCHAR* Name : {TEXT("EmptyHookOverhead"), TEXT("SingleHookOverhead"), TEXT("MultipleHookScaling")})
	{
		Names.Add(Name);
		Commands.Add(Name);
	}
}
bool FPerformanceTestsHookHostCases::RunTest(const FString& Case)
{

	const TArray<int32> Widths = Case == TEXT("MultipleHookScaling")
	                                 ? TArray<int32>{1, 8, 32}
	                                 : TArray<int32>{Case == TEXT("EmptyHookOverhead") ? 0 : 1};
	for (int32 Width : Widths)
	{
		FDispatch F;
		if (!F.Open(*this))
			return false;
		F.bTraceCore = false;
		int64 Calls = 0, NativeCalls = 0;
		auto* BaselineActor = F.World.Get().SpawnActor<AModTestActor>();
		if (!BaselineActor)
			return false;
		TArray<TFunction<void(int32)>> Direct;
		for (int32 I = 0; I < Width; ++I)
		{
			FName Id(*LexToString(I));
			Direct.Emplace([&](int32 V) { NativeCalls += V; });
			auto R = F.Hook(*F.A, Id, EStage::Pre,
			                [&](int32 V) -> FDecision
			                {
				                Calls += V + 1;
				                return {};
			                });
			if (!R.IsSuccess())
				return TestTrue(TEXT("Install measured callback"), false);
		}
		constexpr int32 N = 2048;
		if (!MeasurePair(
		        *this, Case + FString::Printf(TEXT("/%d"), Width), N,
		        [&](int32)
		        {
			        auto R = F.Call(0);
			        return R.bCommitted && R.Error == EErr::None ? R.Value : -1;
		        },
		        [&](int32)
		        {
			        for (auto& Callback : Direct)
				        Callback(1);
			        return BaselineActor->NativeChange(0);
		        },
		        int64(N) * 100))
			return false;
		TestEqual(TEXT("Equivalent callback workloads"), Calls, int64(8) * N * Width);
		TestEqual(TEXT("Direct comparison dispatched the same callbacks"), NativeCalls, Calls);
	}
	return !HasAnyErrors();
}
} // namespace Mod::Tests
#endif
