// Copyright (c) 2026 Nelaric Contributors
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "ModTestSave.h"

namespace Mod::Tests
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFunctionalSaveRoundTripTest,
                                 "Nelaric.TestSuite.Runtime.FunctionalTests.Editor.Save.SaveRoundTrip",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFunctionalSaveRoundTripTest::RunTest(const FString&)
{
	FTestSaveFile File;
	const auto Original = SaveSnapshot();
	Extension::FModSaveSnapshot Loaded;
	FString Error;
	if (!Extension::FModExtensionSave::WriteNewFile(File.Path, Original, Error) ||
	    !Extension::FModExtensionSave::ReadFile(File.Path, Loaded, Error))
	{
		AddError(Error);
		return false;
	}
	TestEqual(TEXT("Game version"), Loaded.GameVersion, Original.GameVersion);
	TestEqual(TEXT("Base release"), Loaded.BaseRelease, Original.BaseRelease);
	TestEqual(TEXT("Host contract"), Loaded.ExportContract, Original.ExportContract);
	return TestTrue(TEXT("Opaque business bytes round trip"), Loaded.GameData == Original.GameData);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFunctionalSaveModDataTest,
                                 "Nelaric.TestSuite.Runtime.FunctionalTests.Editor.Save.SaveModData",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFunctionalSaveModDataTest::RunTest(const FString&)
{
	FTestSaveFile File;
	auto Original = SaveSnapshot();
	Original.Mods.Add(SaveRecord());
	auto Second = SaveRecord();
	Second.ModId = TEXT("other-mod");
	Second.Blocks[0].Version = 2;
	Second.Blocks[0].Bytes = {19, 1};
	Original.Mods.Add(Second);
	Extension::FModSaveSnapshot Loaded;
	FString Error;
	if (!Extension::FModExtensionSave::WriteNewFile(File.Path, Original, Error) ||
	    !Extension::FModExtensionSave::ReadFile(File.Path, Loaded, Error) ||
	    !TestEqual(TEXT("Two Mod namespaces"), Loaded.Mods.Num(), 2))
	{
		AddError(Error);
		return false;
	}
	for (int32 Index = 0; Index < Original.Mods.Num(); ++Index)
	{
		const auto& Expected = Original.Mods[Index];
		const auto& Actual = Loaded.Mods[Index];
		TestEqual(TEXT("Mod namespace"), Actual.ModId, Expected.ModId);
		TestEqual(TEXT("Shared release"), Actual.ReleaseId, Expected.ReleaseId);
		TestEqual(TEXT("Original artifact digest"), Actual.ArchiveDigest, Expected.ArchiveDigest);
		if (!TestEqual(TEXT("One block per namespace"), Actual.Blocks.Num(), 1))
		{
			return false;
		}
		TestEqual(TEXT("Block name within the namespace"), Actual.Blocks[0].Id, Expected.Blocks[0].Id);
		TestEqual(TEXT("Schema version"), Actual.Blocks[0].Version, Expected.Blocks[0].Version);
		TestTrue(TEXT("Block bytes belong to the right Mod"), Actual.Blocks[0].Bytes == Expected.Blocks[0].Bytes);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFunctionalSaveStableReferenceTest,
                                 "Nelaric.TestSuite.Runtime.FunctionalTests.Editor.Save.SaveStableReference",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFunctionalSaveStableReferenceTest::RunTest(const FString&)
{
	FTestSaveFile File;
	auto Original = SaveSnapshot();
	Original.Mods.Add(SaveRecord());
	Original.References.Add({Original.Mods[0].ModId, TEXT("weapon"), TEXT("bow-1")});
	Extension::FModSaveSnapshot Loaded;
	FString Error;
	if (!Extension::FModExtensionSave::WriteNewFile(File.Path, Original, Error) ||
	    !Extension::FModExtensionSave::ReadFile(File.Path, Loaded, Error) ||
	    !TestEqual(TEXT("One persistent reference"), Loaded.References.Num(), 1))
	{
		AddError(Error);
		return false;
	}
	const auto& Reference = Loaded.References[0];
	TestEqual(TEXT("Logical Mod identity"), Reference.ModId, Original.Mods[0].ModId);
	TestEqual(TEXT("Logical content slot"), Reference.Slot, FString(TEXT("weapon")));
	return TestEqual(TEXT("Logical content identity"), Reference.Id, FString(TEXT("bow-1")));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFunctionalSaveReferenceRebindingTest,
                                 "Nelaric.TestSuite.Runtime.FunctionalTests.Editor.Save.SaveReferenceRebinding",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFunctionalSaveReferenceRebindingTest::RunTest(const FString&)
{
	FTestSaveFile File;
	auto Original = SaveSnapshot();
	const FString ObjectId(TEXT("world.object.42"));
	Original.References.Add({{}, {}, ObjectId});
	FTestWorld OriginalWorld;
	const AActor* OldActor = OriginalWorld.Get().SpawnActor<AActor>();
	if (!TestNotNull(TEXT("Original game object"), OldActor))
	{
		return false;
	}
	FString Error;
	if (!Extension::FModExtensionSave::WriteNewFile(File.Path, Original, Error))
	{
		AddError(Error);
		return false;
	}
	OriginalWorld.Close();
	FTestWorld RestoredWorld(true);
	auto* Extensions = ReadyExtensions(*this, RestoredWorld);
	auto* NewActor = RestoredWorld.Get().SpawnActor<AActor>();
	if (!Extensions || !TestNotNull(TEXT("Restored game object"), NewActor))
	{
		return false;
	}
	Extension::FModSaveSnapshot Loaded;
	Extension::FModSaveSnapshot Migrated;
	AActor* Resolved = nullptr;
	auto Policy = SavePolicy(Original);
	Policy.ValidateObjectReference = [&](const auto& Reference)
	{
		Resolved = Reference.Id == ObjectId ? NewActor : nullptr;
		return Resolved != nullptr;
	};
	if (!Extension::FModExtensionSave::ReadFile(File.Path, Loaded, Error) ||
	    !Extension::FModExtensionSave::Migrate(*Extensions, Policy, Loaded, Migrated, Error))
	{
		AddError(Error);
		return false;
	}
	TestTrue(TEXT("The saved ID resolved a different instance in the restored World"),
	         Resolved == NewActor && Resolved != OldActor);
	return TestEqual(TEXT("Resolved object belongs to the restored World"), Resolved->GetWorld(), &RestoredWorld.Get());
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFunctionalSaveMigrationTest,
                                 "Nelaric.TestSuite.Runtime.FunctionalTests.Editor.Save.SaveMigration",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFunctionalSaveMigrationTest::RunTest(const FString&)
{
	FTestWorld World(true);
	auto* Extensions = ReadyExtensions(*this, World);
	if (!Extensions)
	{
		return false;
	}
	const auto Original = SaveSnapshot();
	auto Policy = SavePolicy(Original);
	Policy.GameVersion = 3;
	TArray<uint32> Versions;
	Extension::FModSaveMigration First = [&Versions](auto& Bytes, FString&)
	{
		Versions.Add(1);
		Bytes.Add(17);
		return true;
	};
	Extension::FModSaveMigration Second = [&Versions](auto& Bytes, FString&)
	{
		Versions.Add(2);
		Bytes.Add(18);
		return true;
	};
	Policy.FindMigration = [&](FStringView ModId, FStringView Block,
	                           uint32 Version) -> const Extension::FModSaveMigration*
	{
		if (!ModId.IsEmpty() || Block != TEXT("game"))
		{
			return nullptr;
		}
		return Version == 1 ? &First : Version == 2 ? &Second : nullptr;
	};
	Extension::FModSaveSnapshot Migrated;
	FString Error;
	if (!Extension::FModExtensionSave::Migrate(*Extensions, Policy, Original, Migrated, Error))
	{
		AddError(Error);
		return false;
	}
	TestTrue(TEXT("Applied explicit version steps in order"), Versions == TArray<uint32>({1, 2}));
	TestEqual(TEXT("Final game schema"), Migrated.GameVersion, 3u);
	TestEqual(TEXT("Original game schema preserved"), Original.GameVersion, 1u);
	return TestTrue(TEXT("Migration preserves original bytes and appends both steps"),
	                Migrated.GameData == TArray<uint8>({0, 52, 255, 7, 0, 17, 18}) && Original.GameData.Num() == 5);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFunctionalSaveOptionalModMissingTest,
                                 "Nelaric.TestSuite.Runtime.FunctionalTests.Editor.Save.SaveOptionalModMissing",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFunctionalSaveOptionalModMissingTest::RunTest(const FString&)
{
	FTestWorld World(true);
	auto* Extensions = ReadyExtensions(*this, World);
	if (!Extensions)
	{
		return false;
	}
	auto Original = SaveSnapshot();
	Original.Mods.Add(SaveRecord());
	Original.Mods[0].bRequired = false;
	Extension::FModSaveSnapshot Migrated;
	FString Error;
	if (!Extension::FModExtensionSave::Migrate(*Extensions, SavePolicy(Original), Original, Migrated, Error) ||
	    !TestEqual(TEXT("Retain one missing optional Mod"), Migrated.Mods.Num(), 1) ||
	    !TestEqual(TEXT("Retain its opaque block"), Migrated.Mods[0].Blocks.Num(), 1))
	{
		AddError(Error);
		return false;
	}
	const auto& Preserved = Migrated.Mods[0];
	TestEqual(TEXT("Preserve original release"), Preserved.ReleaseId, Original.Mods[0].ReleaseId);
	TestFalse(TEXT("Optional record remains optional"), Preserved.bRequired);
	TestEqual(TEXT("Preserve unknown schema"), Preserved.Blocks[0].Version, Original.Mods[0].Blocks[0].Version);
	return TestTrue(TEXT("Preserve block bytes"), Preserved.Blocks[0].Bytes == Original.Mods[0].Blocks[0].Bytes);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFunctionalSaveRequiredModMissingTest,
                                 "Nelaric.TestSuite.Runtime.FunctionalTests.Editor.Save.SaveRequiredModMissing",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFunctionalSaveRequiredModMissingTest::RunTest(const FString&)
{
	FTestWorld World(true);
	auto* Extensions = ReadyExtensions(*this, World);
	if (!Extensions)
	{
		return false;
	}
	auto Original = SaveSnapshot();
	Original.Mods.Add(SaveRecord());
	FString Error;
	TestFalse(TEXT("Required missing Mod prevents save admission"),
	          Extension::FModExtensionSave::Admit(*Extensions, SavePolicy(Original), Original, Error));
	return TestEqual(TEXT("Report the exact missing Mod"), Error,
	                 FString(TEXT("testsuite.mod: required save package is unavailable.")));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFunctionalSaveCompatibilityTest,
                                 "Nelaric.TestSuite.Runtime.FunctionalTests.Editor.Save.SaveCompatibility",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFunctionalSaveCompatibilityTest::RunTest(const FString&)
{
	FTestWorld World(true);
	auto* Extensions = ReadyExtensions(*this, World);
	if (!Extensions)
	{
		return false;
	}
	const auto Original = SaveSnapshot();
	auto Policy = SavePolicy(Original);
	Policy.ExportContract = TEXT("current-contract");
	FString Error;
	TestFalse(TEXT("A changed contract must be explicitly approved"),
	          Extension::FModExtensionSave::Admit(*Extensions, Policy, Original, Error));
	TestEqual(TEXT("Incompatible host diagnostic"), Error,
	          FString(TEXT("The save requires a different base release or export contract.")));
	Policy.AcceptOlderHost = [](const auto& Snapshot) { return Snapshot.ExportContract == TEXT("testsuite-contract"); };
	return TestTrue(TEXT("Host-approved prior contract is admitted"),
	                Extension::FModExtensionSave::Admit(*Extensions, Policy, Original, Error));
}

} // namespace Mod::Tests

#endif
