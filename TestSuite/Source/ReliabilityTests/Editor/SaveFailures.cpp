// Copyright (c) 2026 Nelaric Contributors
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "ModTestSave.h"

namespace Mod::Tests
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FReliabilityCorruptedSaveTest,
                                 "Nelaric.TestSuite.Runtime.ReliabilityTests.Editor.Save.CorruptedSave",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FReliabilityCorruptedSaveTest::RunTest(const FString&)
{
	FTestSaveFile OriginalFile;
	FTestSaveFile TruncatedFile;
	const auto Original = SaveSnapshot();
	FString Error;
	if (!Extension::FModExtensionSave::WriteNewFile(OriginalFile.Path, Original, Error))
	{
		AddError(Error);
		return false;
	}
	TArray<uint8> FullBytes;
	if (!TestTrue(TEXT("Read original save bytes"), FFileHelper::LoadFileToArray(FullBytes, *OriginalFile.Path)) ||
	    !TestTrue(TEXT("Real save size permits truncation"), FullBytes.Num() > 1))
	{
		return false;
	}
	TArray<uint8> Trimmed = FullBytes;
	Trimmed.Pop();
	if (!TestTrue(TEXT("Write truncated copy"), FFileHelper::SaveArrayToFile(Trimmed, *TruncatedFile.Path)))
	{
		return false;
	}
	auto Result = Original;
	TestFalse(TEXT("Reject truncated save"), Extension::FModExtensionSave::ReadFile(TruncatedFile.Path, Result, Error));
	TestEqual(TEXT("Corruption diagnostic"), Error, FString(TEXT("The save file is invalid or unavailable.")));
	TestTrue(TEXT("Destination snapshot is intact"), Result.GameData == Original.GameData);
	TArray<uint8> Current;
	return TestTrue(TEXT("Original file stays intact"),
	                FFileHelper::LoadFileToArray(Current, *OriginalFile.Path) && Current == FullBytes);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FReliabilitySaveVersionMismatchTest,
                                 "Nelaric.TestSuite.Runtime.ReliabilityTests.Editor.Save.SaveVersionMismatch",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FReliabilitySaveVersionMismatchTest::RunTest(const FString&)
{
	FTestWorld World(true);
	auto* Extensions = ReadyExtensions(*this, World);
	if (!Extensions)
	{
		return false;
	}
	auto Original = SaveSnapshot();
	Original.GameVersion = 3;
	auto Policy = SavePolicy(Original);
	Policy.GameVersion = 2;
	auto Result = SaveSnapshot();
	FString Error;
	TestFalse(TEXT("Reject a newer snapshot"),
	          Extension::FModExtensionSave::Migrate(*Extensions, Policy, Original, Result, Error));
	TestTrue(TEXT("Report the actual version pair"), Error.Contains(TEXT("unsupported schema 3 -> 2")));
	return TestEqual(TEXT("Failure did not publish a new result"), Result.GameVersion, 1u);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FReliabilitySaveMigrationFailureTest,
                                 "Nelaric.TestSuite.Runtime.ReliabilityTests.Editor.Save.SaveMigrationFailure",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FReliabilitySaveMigrationFailureTest::RunTest(const FString&)
{
	FTestWorld World(true);
	auto* Extensions = ReadyExtensions(*this, World);
	if (!Extensions)
	{
		return false;
	}
	FTestSaveFile File;
	const auto Original = SaveSnapshot();
	FString Error;
	if (!Extension::FModExtensionSave::WriteNewFile(File.Path, Original, Error))
	{
		AddError(Error);
		return false;
	}
	auto Policy = SavePolicy(Original);
	Policy.GameVersion = 2;
	Extension::FModSaveMigration Failing = [](auto& Bytes, FString& Detail)
	{
		Bytes.Reset();
		Detail = TEXT("unsupported fixture data");
		return false;
	};
	Policy.FindMigration = [&Failing](FStringView, FStringView, uint32) { return &Failing; };
	auto Result = Original;
	TestFalse(TEXT("Migration rejection propagates"),
	          Extension::FModExtensionSave::Migrate(*Extensions, Policy, Original, Result, Error));
	TestTrue(TEXT("Report version and callback failure"),
	         Error.Contains(TEXT("migration 1 -> 2 failed")) && Error.Contains(TEXT("unsupported fixture data")));
	TestTrue(TEXT("Failed migration did not publish a partial copy"), Result.GameData == Original.GameData);
	Extension::FModSaveSnapshot Saved;
	return TestTrue(TEXT("Original save remains readable with its original data"),
	                Extension::FModExtensionSave::ReadFile(File.Path, Saved, Error) &&
	                    Saved.GameData == Original.GameData);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FReliabilitySaveWriteFailureTest,
                                 "Nelaric.TestSuite.Runtime.ReliabilityTests.Editor.Save.SaveWriteFailure",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FReliabilitySaveWriteFailureTest::RunTest(const FString&)
{
	FTestSaveFile File;
	auto Original = SaveSnapshot();
	FString Error;
	if (!Extension::FModExtensionSave::WriteNewFile(File.Path, Original, Error))
	{
		AddError(Error);
		return false;
	}
	auto Replacement = Original;
	Replacement.GameData = {99, 88};
	TestFalse(TEXT("Reject overwriting a populated save slot"),
	          Extension::FModExtensionSave::WriteNewFile(File.Path, Replacement, Error));
	TestEqual(TEXT("Existing destination diagnostic"), Error,
	          FString(TEXT("A save already exists at the destination.")));
	Extension::FModSaveSnapshot Current;
	return TestTrue(TEXT("Original slot restored with original data"),
	                Extension::FModExtensionSave::ReadFile(File.Path, Current, Error) &&
	                    Current.GameData == Original.GameData);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FReliabilityInvalidPersistentReferenceTest,
                                 "Nelaric.TestSuite.Runtime.ReliabilityTests.Editor.Save.InvalidPersistentReference",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FReliabilityInvalidPersistentReferenceTest::RunTest(const FString&)
{
	FTestWorld World(true);
	auto* Extensions = ReadyExtensions(*this, World);
	if (!Extensions)
	{
		return false;
	}
	auto Original = SaveSnapshot();
	Original.References.Add({{}, {}, TEXT("removed-object")});
	auto Policy = SavePolicy(Original);
	Policy.ValidateObjectReference = [](const auto&) { return false; };
	auto Result = SaveSnapshot();
	FString Error;
	TestFalse(TEXT("Reject an unresolvable logical reference"),
	          Extension::FModExtensionSave::Migrate(*Extensions, Policy, Original, Result, Error));
	TestTrue(TEXT("Diagnostic identifies the original logical object"),
	         Error.Contains(TEXT("unresolved save reference removed-object")));
	return TestTrue(TEXT("No unresolved reference was published"), Result.References.IsEmpty());
}

} // namespace Mod::Tests

#endif
