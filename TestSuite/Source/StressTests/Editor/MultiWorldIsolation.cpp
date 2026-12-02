// Copyright (c) 2026 Nelaric Contributors
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS && !MOD_API_BOOTSTRAP && __has_include("ModTestActor.h")
#include "../../Infrastructure/Fixtures/Dispatch.h"

namespace Mod::Tests
{
IMPLEMENT_COMPLEX_AUTOMATION_TEST(FStressTestsLifecycleHostCases, "Nelaric.TestSuite.Host.StressTests.Editor.Lifecycle",
                                  EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
void FStressTestsLifecycleHostCases::GetTests(TArray<FString>& Names, TArray<FString>& Commands) const
{
	for (const TCHAR* Name : {TEXT("MultiWorldIsolation")})
	{
		Names.Add(Name);
		Commands.Add(Name);
	}
}
bool FStressTestsLifecycleHostCases::RunTest(const FString& Case)
{

	TArray<TUniquePtr<FDispatch>> Worlds;
	int32 Seen[4] = {};
	for (int32 I = 0; I < 4; ++I)
	{
		auto& F = *Worlds.Add_GetRef(MakeUnique<FDispatch>());
		if (!F.Open(*this))
			return false;
		if (!F.Listen(*F.A, ActorEvent, TEXT("same-key"),
		              [&, I](int32 V)
		              {
			              Seen[I] += V;
			              return EErr::None;
		              })
		         .IsSuccess())
			return TestTrue(TEXT("World-local subscriptions"), false);
	}
	for (int32 I = 0; I < 4; ++I)
		Worlds[I]->Actor->ValueChanged(I + 1);
	Worlds[1]->Bus->Stop();
	for (int32 I : {0, 2, 3})
		Worlds[I]->Actor->ValueChanged(10);
	for (int32 I = 0; I < 4; ++I)
		TestEqual(TEXT("Only selected World's subscribers observe each publication"), Seen[I],
		          I + 1 + (I == 1 ? 0 : 10));
	return !HasAnyErrors();
}
} // namespace Mod::Tests
#endif
