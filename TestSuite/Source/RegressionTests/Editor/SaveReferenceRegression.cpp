// Copyright (c) 2026 Nelaric Contributors
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "ModTestSave.h"

namespace Mod::Tests
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRegressionReferencedOptionalModMissingTest,
                                 "Nelaric.TestSuite.Runtime.RegressionTests.Editor.Save.ReferencedOptionalModMissing",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRegressionReferencedOptionalModMissingTest::RunTest(const FString&)
{
	FTestWorld World(true);
	auto* Extensions = ReadyExtensions(*this, World);
	if (!Extensions)
	{
		return false;
	}
	// Older saves could retain an optional flag after adding a reference.
	FTestSaveFile File;
	auto Original = SaveSnapshot();
	Original.Mods.Add(SaveRecord());
	Original.Mods[0].bRequired = false;
	Original.References.Add({Original.Mods[0].ModId, {}, TEXT("persistent-object")});
	Extension::FModSaveSnapshot Loaded;
	FString Error;
	if (!Extension::FModExtensionSave::WriteNewFile(File.Path, Original, Error) ||
	    !Extension::FModExtensionSave::ReadFile(File.Path, Loaded, Error))
	{
		AddError(Error);
		return false;
	}
	const auto Policy = SavePolicy(Original);
	TestFalse(TEXT("Missing Mod with a persistent reference is required despite the old flag"),
	          Extension::FModExtensionSave::Admit(*Extensions, Policy, Loaded, Error));
	TestEqual(TEXT("Referenced Mod diagnostic"), Error,
	          FString(TEXT("testsuite.mod: required save package is unavailable.")));
	Loaded.References.Reset();
	return TestTrue(TEXT("The same missing Mod without a reference remains optional"),
	                Extension::FModExtensionSave::Admit(*Extensions, Policy, Loaded, Error));
}

} // namespace Mod::Tests

#endif
