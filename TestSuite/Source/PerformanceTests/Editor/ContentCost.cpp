// Copyright (c) 2026 Nelaric Contributors
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS && !MOD_API_BOOTSTRAP && __has_include("ModTestActor.h")
#include "../../Infrastructure/Fixtures/Measurements.h"
#include "ModTestSave.h"
#include "GameFramework/Actor.h"

namespace Mod::Tests
{
IMPLEMENT_COMPLEX_AUTOMATION_TEST(FPerformanceTestsContentHostCases,
                                  "Nelaric.TestSuite.Host.PerformanceTests.Editor.Content",
                                  EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
void FPerformanceTestsContentHostCases::GetTests(TArray<FString>& Names, TArray<FString>& Commands) const
{
	for (const TCHAR* Name : {TEXT("ContentResolution")})
	{
		Names.Add(Name);
		Commands.Add(Name);
	}
}
bool FPerformanceTestsContentHostCases::RunTest(const FString& Case)
{

	FTestWorld W(true);
	auto* Bus = W.Get().GetSubsystem<UModExtensionSubsystem>();
	if (!Bus)
		return false;
	Extension::FContentSlot Slot;
	Slot.AssetType = UClass::StaticClass();
	FName SlotId(TEXT("classes")), Key(TEXT("actor"));
	FSoftObjectPath Path(AActor::StaticClass());
	Slot.Defaults.Add(Key, Path);
	auto Defaults = Slot.Defaults;
	if (!TestTrue(TEXT("Define base-game content"), Bus->DefineContentSlot(SlotId, MoveTemp(Slot))) ||
	    !ReadyExtensions(*this, W))
		return false;
	return MeasurePair(
	    *this, Case, 4096,
	    [&](int32)
	    {
		    auto R = Bus->ResolveContent(SlotId, Key);
		    return int32(R.Status == Extension::EContentStatus::Available && R.Path == Path);
	    },
	    [&](int32)
	    {
		    auto* P = Defaults.Find(Key);
		    return int32(P && *P == Path);
	    },
	    4096);
}
} // namespace Mod::Tests
#endif
