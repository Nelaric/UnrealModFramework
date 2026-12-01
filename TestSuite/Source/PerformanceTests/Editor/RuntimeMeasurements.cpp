// Copyright (c) 2026 Nelaric Contributors
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "ModTestRegistry.h"
#include "ModTestSave.h"

namespace Mod::Tests
{
namespace
{
template <class FOperation>
bool Measure(FAutomationTestBase& Test, const TCHAR* Name, int32 Iterations, FOperation Operation)
{
	for (int32 Warm = 0; Warm < Iterations / 10; ++Warm)
	{
		if (!Test.TestTrue(TEXT("Warmup operation result"), Operation()))
		{
			return false;
		}
	}
	TArray<double, TInlineAllocator<7>> Samples;
	for (int32 Sample = 0; Sample < 7; ++Sample)
	{
		int32 Valid = 0;
		const double Start = FPlatformTime::Seconds();
		for (int32 Index = 0; Index < Iterations; ++Index)
		{
			Valid += Operation() ? 1 : 0;
		}
		Samples.Add((FPlatformTime::Seconds() - Start) * 1.0e9 / Iterations);
		if (!Test.TestEqual(TEXT("Correct operations in sample"), Valid, Iterations))
		{
			return false;
		}
	}
	Samples.Sort();
	Test.AddInfo(FString::Printf(TEXT("Measurement %s: %.0f ns/op median [%.0f, %.0f], %d ops x %d"), Name, Samples[3],
	                             Samples[0], Samples.Last(), Iterations, Samples.Num()));
	return true;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPerformanceRegistryLookupTest,
                                 "Nelaric.TestSuite.Runtime.PerformanceTests.Editor.Registry.RegistryLookup",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPerformanceRegistryLookupTest::RunTest(const FString&)
{
	FTestRegistry Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	return Measure(*this, TEXT("Registry BindProvider"), 20000,
	               [&]
	               {
		               auto Binding =
		                   Fixture.Registry.BindProvider(Fixture.TypeId(), Fixture.Signature, Fixture.Caller);
		               if (!Binding.IsSuccess())
		               {
			               return false;
		               }
		               return Binding.GetValue().ResolveCalls(Fixture.TypeId(), Fixture.Signature).IsSuccess();
	               });
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPerformancePermissionCheckTest,
                                 "Nelaric.TestSuite.Runtime.PerformanceTests.Editor.Registry.PermissionCheck",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPerformancePermissionCheckTest::RunTest(const FString&)
{
	FTestRegistry Fixture;
	const FName Granted(TEXT("TestWrite"));
	const FName Denied(TEXT("Denied"));
	if (!Fixture.Open(*this, {Granted}))
	{
		return false;
	}
	const auto MeasureGrant = [&](const TCHAR* Label, const FName& Permission, API::EError Expected)
	{
		return Measure(*this, Label, 50000,
		               [&]
		               {
			               const auto Result = Fixture.Enter(Fixture.Binding, true, MakeArrayView(&Permission, 1));
			               return Result.GetError() == Expected &&
			                      (!Result.IsSuccess() || Result.GetValue() == Fixture.Object.Get());
		               });
	};
	return MeasureGrant(TEXT("Granted call entry"), Granted, API::EError::None) &&
	       MeasureGrant(TEXT("Denied call entry"), Denied, API::EError::PermissionDenied);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPerformanceSaveSerializationTest,
                                 "Nelaric.TestSuite.Runtime.PerformanceTests.Editor.Save.SaveSerialization",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPerformanceSaveSerializationTest::RunTest(const FString&)
{
	FTestSaveFile File;
	auto Original = SaveSnapshot();
	Original.GameData.Init(99, 4096);
	FString Error;
	if (!Extension::FModExtensionSave::WriteNewFile(File.Path, Original, Error))
	{
		AddError(Error);
		return false;
	}
	return Measure(*this, TEXT("Read and deserialize 4 KiB save"), 200,
	               [&]
	               {
		               Extension::FModSaveSnapshot Loaded;
		               return Extension::FModExtensionSave::ReadFile(File.Path, Loaded, Error) &&
		                      Loaded.GameData == Original.GameData && Loaded.GameVersion == Original.GameVersion;
	               });
}

} // namespace Mod::Tests

#endif
