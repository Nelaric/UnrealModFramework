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
	for (const TCHAR* Name :
	     {TEXT("EmptyEventOverhead"), TEXT("EventDispatchOverhead"), TEXT("EventSubscriberScaling")})
	{
		Names.Add(Name);
		Commands.Add(Name);
	}
}
bool FPerformanceTestsEventHostCases::RunTest(const FString& Case)
{

	const TArray<int32> Widths = Case == TEXT("EventSubscriberScaling")
	                                 ? TArray<int32>{1, 8, 32}
	                                 : TArray<int32>{Case == TEXT("EmptyEventOverhead") ? 0 : 1};
	for (int32 Width : Widths)
	{
		FDispatch F;
		if (!F.Open(*this))
			return false;
		F.bTraceCore = false;
		int64 Calls = 0, NativeCalls = 0;

		TArray<TFunction<void(int32)>> Direct;
		for (int32 I = 0; I < Width; ++I)
		{
			FName Id(*LexToString(I));
			Direct.Emplace([&](int32 V) { NativeCalls += V; });
			auto R = F.Listen(*F.A, ActorEvent, Id,
			                  [&](int32 V)
			                  {
				                  Calls += V;
				                  return EErr::None;
			                  });
			if (!R.IsSuccess())
				return TestTrue(TEXT("Install measured callback"), false);
		}
		constexpr int32 N = 2048;
		if (!MeasurePair(
		        *this, Case + FString::Printf(TEXT("/%d"), Width), N,
		        [&](int32)
		        {
			        const auto Before = Calls;
			        F.Actor->ValueChanged(1);
			        return Calls - Before;
		        },
		        [&](int32)
		        {
			        auto Before = NativeCalls;
			        for (auto& Callback : Direct)
				        Callback(1);
			        return NativeCalls - Before;
		        },
		        int64(N) * Width))
			return false;
		TestEqual(TEXT("Equivalent callback workloads"), Calls, int64(8) * N * Width);
		TestEqual(TEXT("Direct comparison dispatched the same callbacks"), NativeCalls, Calls);
	}
	return !HasAnyErrors();
}
} // namespace Mod::Tests
#endif
