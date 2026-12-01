// Copyright (c) 2026 Nelaric Contributors
#pragma once

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "ModExtensionSave.h"
#include "ModExtensionSubsystem.h"
#include "ModTestWorld.h"

namespace Mod::Tests
{
struct FTestSaveFile
{
	FString Path = FPaths::CreateTempFilename(*FPaths::ProjectSavedDir(), TEXT("TestSuiteSave-"), TEXT(".sav"));

	~FTestSaveFile()
	{
		IFileManager::Get().Delete(*Path);
	}

	FTestSaveFile() = default;
	FTestSaveFile(const FTestSaveFile&) = delete;
	FTestSaveFile& operator=(const FTestSaveFile&) = delete;
};

inline Extension::FModSaveSnapshot SaveSnapshot()
{
	Extension::FModSaveSnapshot Snapshot;
	Snapshot.BaseRelease = TEXT("testsuite-release");
	Snapshot.ExportContract = TEXT("testsuite-contract");
	Snapshot.GameData = {0, 52, 255, 7, 0};
	return Snapshot;
}

inline Extension::FModSavePolicy SavePolicy(const Extension::FModSaveSnapshot& Snapshot)
{
	Extension::FModSavePolicy Policy;
	Policy.GameVersion = Snapshot.GameVersion;
	Policy.BaseRelease = Snapshot.BaseRelease;
	Policy.ExportContract = Snapshot.ExportContract;
	return Policy;
}

inline Extension::FModSaveRecord SaveRecord()
{
	Extension::FModSaveRecord Record;
	Record.ModId = TEXT("testsuite.mod");
	Record.ReleaseId = TEXT("mod-release-1");
	Record.CompatibilityDigest = FString::ChrN(64, TEXT('a'));
	Record.ArchiveDigest = FString::ChrN(64, TEXT('b'));
	Record.Blocks.Add({TEXT("progress"), 1, {9, 0, 41}});
	return Record;
}

inline UModExtensionSubsystem* ReadyExtensions(FAutomationTestBase& Test, FTestWorld& World,
                                               Extension::FWorldPolicy Policy = {})
{
	auto* Extensions = World.Get().GetSubsystem<UModExtensionSubsystem>();
	if (!Test.TestNotNull(TEXT("World Extension subsystem"), Extensions))
	{
		return nullptr;
	}
	Policy.Selection.Enabled = TSet<FString>{};
	FString Error;
	if (!Extensions->Prepare(MoveTemp(Policy), Error))
	{
		Test.AddError(TEXT("Prepare World: ") + Error);
		return nullptr;
	}
	if (!Test.TestTrue(TEXT("Prepared World published its plan"), Extensions->IsReady()))
	{
		return nullptr;
	}
	return Extensions;
}
} // namespace Mod::Tests

#endif
