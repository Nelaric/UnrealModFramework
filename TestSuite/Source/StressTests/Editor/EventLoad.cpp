// Copyright (c) 2026 Nelaric Contributors
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS && !MOD_API_BOOTSTRAP && __has_include("ModTestActor.h")
#include "../../Infrastructure/Fixtures/Dispatch.h"

namespace Mod::Tests
{
IMPLEMENT_COMPLEX_AUTOMATION_TEST(FStressTestsEventHostCases, "Nelaric.TestSuite.Host.StressTests.Editor.Event",
                                  EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
void FStressTestsEventHostCases::GetTests(TArray<FString>& Names, TArray<FString>& Commands) const
{
	for (const TCHAR* Name : {TEXT("EventMassPublish"), TEXT("EventMassSubscription")})
	{
		Names.Add(Name);
		Commands.Add(Name);
	}
}
bool FStressTestsEventHostCases::RunTest(const FString& Case)
{

	const bool Many = Case == TEXT("EventMassSubscription");
	// One channel admits at most 256 listeners. Hold all 1000 subscriptions concurrently in four Worlds.
	const int32 WorldCount = Many ? 4 : 1, Width = Many ? 250 : 1, Publications = Many ? 1 : 100000;
	TArray<int32> Seen;
	Seen.Init(0, WorldCount * Width);
	TArray<TUniquePtr<FDispatch>> Worlds;
	TArray<FSub> Tokens;
	for (int32 W = 0; W < WorldCount; ++W)
	{
		auto& F = *Worlds.Add_GetRef(MakeUnique<FDispatch>());
		if (!F.Open(*this))
			return false;
		for (int32 I = 0; I < Width; ++I)
		{
			int32 Index = W * Width + I;
			FName Key(*FString::Printf(TEXT("listener-%d"), I));
			FSub Token;
			if (!Take(*this, TEXT("Register listener in its own World"),
			          F.Listen(*F.A, ActorEvent, Key,
			                   [&, Index](int32 V)
			                   {
				                   Seen[Index] += V;
				                   return EErr::None;
			                   }),
			          Token))
				return false;
			Tokens.Add(Token);
		}
	}
	for (int32 W = 0; W < WorldCount; ++W)
	{
		auto& F = *Worlds[W];
		for (int32 I = 0; I < Publications; ++I)
			F.Actor->ValueChanged(W + 1);
	}
	for (int32 Index = 0; Index < Tokens.Num(); ++Index)
	{
		int32 W = Index / Width;
		auto& F = *Worlds[W];
		if (!TestEqual(TEXT("No missed, duplicate or cross-World delivery"), Seen[Index], Publications * (W + 1)))
			return false;
		F.Bus->Unregister(*F.A, Tokens[Index]);
		if (F.Bus->GetSubscriptionStatus(*F.A, Tokens[Index]) != Extension::ESubscriptionStatus::Inactive)
			return TestTrue(TEXT("Listener released"), false);
	}
	const auto AfterRelease = Seen;
	for (auto& F : Worlds)
		F->Actor->ValueChanged(9);
	return TestTrue(TEXT("No stale delivery after unregistering every listener"), Seen == AfterRelease);
}
} // namespace Mod::Tests
#endif
