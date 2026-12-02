// Copyright (c) 2026 Nelaric Contributors
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS && !MOD_API_BOOTSTRAP && __has_include("ModTestActor.h")
#include "../../Infrastructure/Fixtures/Dispatch.h"

namespace Mod::Tests
{
IMPLEMENT_COMPLEX_AUTOMATION_TEST(FStressTestsHookHostCases, "Nelaric.TestSuite.Host.StressTests.Editor.Hook",
                                  EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
void FStressTestsHookHostCases::GetTests(TArray<FString>& Names, TArray<FString>& Commands) const
{
	for (const TCHAR* Name : {TEXT("HookMassDispatch"), TEXT("HookMassRegistration")})
	{
		Names.Add(Name);
		Commands.Add(Name);
	}
}
bool FStressTestsHookHostCases::RunTest(const FString& Case)
{

	FDispatch F;
	if (!F.Open(*this))
		return false;
	F.bTraceCore = false;
	int64 Received = 0;
	const bool Many = Case == TEXT("HookMassRegistration");
	const int32 Width = Many ? 256 : 1;
	for (int32 Round = 0; Round < (Many ? 1 : 1); ++Round)
	{
		TArray<FSub> Handles;
		TArray<int32> PerListener;
		PerListener.Init(0, Width);
		for (int32 I = 0; I < Width; ++I)
		{
			FName Id(*FString::Printf(TEXT("listener-%d-%d"), Round, I));
			FSub Token;
			auto R = F.Hook(*F.A, Id, EStage::Pre,
			                [&, I](int32 V) -> FDecision
			                {
				                Received += V;
				                ++PerListener[I];
				                return {};
			                });
			if (!Take(*this, TEXT("Register independent listener"), MoveTemp(R), Token))
				return false;
			Handles.Add(Token);
		}
		const int32 N = Many ? 1 : 100000;
		for (int32 I = 0; I < N; ++I)
		{
			const auto R = F.Call(1);
			if (!R.bCommitted || R.Error != EErr::None || R.Value != 101 + I)
				return TestTrue(TEXT("Incorrect Hook core dispatch"), false);
		}
		for (int32 NCalls : PerListener)
			if (NCalls != N)
				return TestTrue(TEXT("Delivery count for individual listener"), false);
		for (auto H : Handles)
		{
			F.Bus->Unregister(*F.A, H);
			if (F.Bus->GetSubscriptionStatus(*F.A, H) != Extension::ESubscriptionStatus::Inactive)
				return TestTrue(TEXT("Remove each listener"), false);
		}
		const auto Before = Received;
		F.Call(0);
		if (Before != Received)
			return TestTrue(TEXT("Stale listener received a call"), false);
	}
	return TestEqual(TEXT("Total observed deliveries"), Received, int64(Many ? 256 : 100000));
}
} // namespace Mod::Tests
#endif
