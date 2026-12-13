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
	A.Guid = FGuid(1, 2, 3, 4);
	A.ModId = A.Guid.ToString(EGuidFormats::Digits).ToLower();
	A.Version = TEXT("1.0.0");
	A.ArchiveSha256 = TEXT("first");
	Loader::FMountedPackage B = A;
	B.ArchiveSha256 = TEXT("second");
	const Loader::FMountedPackage* Candidates[] = {&A, &B};
	TArray<int32> Order;
	FString Error;
	TestTrue(TEXT("Two platform archives of one revision are admitted once"),
	         Loader::ResolvePackageOrder(Candidates, {}, Order, Error));
	TestTrue(TEXT("The first copy represents the revision"), Order == TArray<int32>({0}));
	B.Version = TEXT("2.0.0");
	TestFalse(TEXT("Distinct revisions cannot implicitly share one ID"),
	          Loader::ResolvePackageOrder(Candidates, {}, Order, Error));
	TestTrue(TEXT("No candidate admitted without conflict resolution"), Order.IsEmpty());
	return TestEqual(TEXT("Revision conflict diagnostic"), Error,
	                 A.ModId + TEXT(": multiple eligible revisions. Select an exact version."));
}

} // namespace Mod::Tests

#endif
