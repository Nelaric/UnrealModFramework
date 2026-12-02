// Copyright (c) 2026 Nelaric Contributors
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "ModLoader.h"

namespace Mod::Tests
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FReliabilityMissingRequiredModTest,
                                 "Nelaric.TestSuite.Runtime.ReliabilityTests.Editor.Packages.MissingRequiredMod",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FReliabilityMissingRequiredModTest::RunTest(const FString&)
{
	TArray<int32> Order = {99};
	Loader::FPackageSelection Selection;
	Selection.Required.Add(TEXT("required"));
	FString Error;
	TestFalse(TEXT("Unavailable required Mod rejects planning"),
	          Loader::ResolvePackageOrder({}, Selection, Order, Error));
	TestTrue(TEXT("Failure clears earlier output"), Order.IsEmpty());
	return TestEqual(TEXT("Missing required Mod diagnostic"), Error,
	                 FString(TEXT("required: the required archive is unavailable or excluded.")));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FReliabilityDependencyCycleTest,
                                 "Nelaric.TestSuite.Runtime.ReliabilityTests.Editor.Packages.DependencyCycle",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FReliabilityDependencyCycleTest::RunTest(const FString&)
{
	Loader::FMountedPackage A;
	A.ModId = TEXT("a");
	Loader::FMountedPackage B;
	B.ModId = TEXT("b");
	A.Version = B.Version = TEXT("1.0.0");
	A.Extensions.Mods.Add({B.ModId, {}, true});
	B.Extensions.Mods.Add({A.ModId, {}, true});
	const Loader::FMountedPackage* Candidates[] = {&B, &A};
	TArray<int32> Order;
	FString Error;
	TestFalse(TEXT("Cyclic plan fails"), Loader::ResolvePackageOrder(Candidates, {}, Order, Error));
	TestTrue(TEXT("No partial order is returned"), Order.IsEmpty());
	return TestEqual(TEXT("Cycle reports both participants in stable order"), Error,
	                 FString(TEXT("Package dependency cycle affects: a, b")));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FReliabilityIncompatibleModsTest,
                                 "Nelaric.TestSuite.Runtime.ReliabilityTests.Editor.Packages.IncompatibleMods",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FReliabilityIncompatibleModsTest::RunTest(const FString&)
{
	Loader::FMountedPackage A;
	A.ModId = TEXT("a");
	Loader::FMountedPackage B;
	B.ModId = TEXT("b");
	A.Extensions.IncompatibleMods.Add(B.ModId);
	const Loader::FMountedPackage* Candidates[] = {&B, &A};
	TArray<int32> Order;
	FString Error;
	TestFalse(TEXT("Reject mutually excluded package set"), Loader::ResolvePackageOrder(Candidates, {}, Order, Error));
	TestTrue(TEXT("No partial order"), Order.IsEmpty());
	return TestEqual(TEXT("Show both package IDs"), Error, FString(TEXT("a: incompatible with b")));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FReliabilityDuplicateModIdentityTest,
                                 "Nelaric.TestSuite.Runtime.ReliabilityTests.Editor.Packages.DuplicateModIdentity",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FReliabilityDuplicateModIdentityTest::RunTest(const FString&)
{
	Loader::FMountedPackage A;
	A.ModId = TEXT("same");
	A.ArchiveSha256 = TEXT("first");
	Loader::FMountedPackage B = A;
	B.ArchiveSha256 = TEXT("second");
	const Loader::FMountedPackage* Candidates[] = {&A, &B};
	TArray<int32> Order;
	FString Error;
	TestFalse(TEXT("Distinct archives cannot implicitly share one ID"),
	          Loader::ResolvePackageOrder(Candidates, {}, Order, Error));
	TestTrue(TEXT("No candidate admitted without conflict resolution"), Order.IsEmpty());
	return TestEqual(TEXT("Archive conflict diagnostic"), Error,
	                 FString(TEXT("same: multiple eligible archives. Select an exact archive digest.")));
}

} // namespace Mod::Tests

#endif
