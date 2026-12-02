// Copyright (c) 2026 Nelaric Contributors
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "ModLoader.h"

namespace Mod::Tests
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnitVersionRangeTest,
                                 "Nelaric.TestSuite.Runtime.UnitTests.Editor.Packages.VersionRange",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnitVersionRangeTest::RunTest(const FString&)
{
	const Loader::FVersionRange Range{TEXT("1.9.0"), TEXT("2.0.0")};
	TestFalse(TEXT("Below lower bound"), Range.Contains(TEXT("1.8.9")));
	TestTrue(TEXT("Lower bound inclusive"), Range.Contains(TEXT("1.9.0")));
	TestTrue(TEXT("Compare numeric version components"), Range.Contains(TEXT("1.10.0")));
	TestFalse(TEXT("Upper bound exclusive"), Range.Contains(TEXT("2.0.0")));
	return TestFalse(TEXT("Reject nonnumeric version"), Range.Contains(TEXT("1.invalid")));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnitDependencyOrderTest,
                                 "Nelaric.TestSuite.Runtime.UnitTests.Editor.Packages.DependencyOrder",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnitDependencyOrderTest::RunTest(const FString&)
{
	Loader::FMountedPackage Client;
	Client.ModId = TEXT("a-client");
	Client.Extensions.Mods.Add({TEXT("z-library"), {TEXT("1.0.0"), TEXT("2.0.0")}, true});
	Loader::FMountedPackage Library;
	Library.ModId = TEXT("z-library");
	Library.Version = TEXT("1.2.0");
	const Loader::FMountedPackage* Candidates[] = {&Client, &Library};
	TArray<int32> Order;
	FString Error;
	if (!TestTrue(TEXT("Resolve dependencies: ") + Error, Loader::ResolvePackageOrder(Candidates, {}, Order, Error)))
	{
		AddError(Error);
		return false;
	}
	return TestTrue(TEXT("Dependency before the alphabetically earlier consumer"), Order == TArray<int32>({1, 0}));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnitPackageSelectionTest,
                                 "Nelaric.TestSuite.Runtime.UnitTests.Editor.Packages.PackageSelection",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnitPackageSelectionTest::RunTest(const FString&)
{
	Loader::FMountedPackage First;
	First.ModId = TEXT("library");
	First.ArchiveSha256 = TEXT("archive-first");
	Loader::FMountedPackage Pinned = First;
	Pinned.ArchiveSha256 = TEXT("archive-pinned");
	Loader::FMountedPackage Disabled;
	Disabled.ModId = TEXT("disabled");
	const Loader::FMountedPackage* Candidates[] = {&First, &Disabled, &Pinned};
	Loader::FPackageSelection Selection;
	Selection.Enabled = TSet<FString>{TEXT("library")};
	Selection.Required.Add(TEXT("library"));
	Selection.Archives.Add(First.ModId, Pinned.ArchiveSha256);
	TArray<int32> Order;
	FString Error;
	if (!TestTrue(TEXT("Resolve selected revision"), Loader::ResolvePackageOrder(Candidates, Selection, Order, Error)))
	{
		AddError(Error);
		return false;
	}
	TestTrue(TEXT("Only the pinned enabled archive is selected"), Order == TArray<int32>({2}));
	Selection.Archives[First.ModId] = TEXT("absent");
	TestFalse(TEXT("An unavailable required pin fails"),
	          Loader::ResolvePackageOrder(Candidates, Selection, Order, Error));
	TestTrue(TEXT("No partial plan"), Order.IsEmpty());
	return TestEqual(TEXT("Identify the unavailable required archive"), Error,
	                 FString(TEXT("library: the required archive is unavailable or excluded.")));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnitPackagePlanHashTest,
                                 "Nelaric.TestSuite.Runtime.UnitTests.Editor.Packages.PackagePlanHash",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnitPackagePlanHashTest::RunTest(const FString&)
{
	const FString Before = Loader::HashPackagePlan(TEXT("abc"));
	TestEqual(TEXT("SHA-256 of canonical UTF-8 bytes"), Before,
	          FString(TEXT("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad")));
	TestEqual(TEXT("Identical canonical plan"), Loader::HashPackagePlan(TEXT("abc")), Before);
	return TestNotEqual(TEXT("Changed ordered plan"), Loader::HashPackagePlan(TEXT("acb")), Before);
}

} // namespace Mod::Tests

#endif
