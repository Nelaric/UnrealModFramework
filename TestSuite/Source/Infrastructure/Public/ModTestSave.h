// Copyright (c) 2026 Nelaric Contributors
/** @file ModTestSave.h
 * @brief Provides save helpers for extension persistence tests.
 * @details Part of the TestSuite integration infrastructure.
 */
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
/// Owns a temporary save path and removes its file on destruction.
struct FTestSaveFile
{
	/// Unique save path under the project's Saved directory.
	FString Path = FPaths::CreateTempFilename(*FPaths::ProjectSavedDir(), TEXT("TestSuiteSave-"), TEXT(".sav"));

	/// Removes the save file if the test created it.
	~FTestSaveFile()
	{
		IFileManager::Get().Delete(*Path);
	}

	/// Chooses a temporary path for a save test.
	FTestSaveFile() = default;

	/// Prevents two fixtures from owning the same temporary save path.
	FTestSaveFile(const FTestSaveFile&) = delete;

	/// Disallows assigning ownership of another fixture's save path.
	FTestSaveFile& operator=(const FTestSaveFile&) = delete;
};

/// Creates a snapshot with fixed game data and compatibility identifiers.
inline Extension::FModSaveSnapshot SaveSnapshot()
{
	Extension::FModSaveSnapshot Snapshot;
	Snapshot.BaseRelease = TEXT("testsuite-release");
	Snapshot.ExportContract = TEXT("testsuite-contract");
	Snapshot.GameData = {0, 52, 255, 7, 0};
	return Snapshot;
}

/// Creates a read policy matching the snapshot's compatibility identifiers.
inline Extension::FModSavePolicy SavePolicy(const Extension::FModSaveSnapshot& Snapshot)
{
	Extension::FModSavePolicy Policy;
	Policy.GameVersion = Snapshot.GameVersion;
	Policy.BaseRelease = Snapshot.BaseRelease;
	Policy.ExportContract = Snapshot.ExportContract;
	return Policy;
}

/// Creates a mod record with fixed digests and a versioned data block.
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

/** @brief Prepares the World's extension subsystem with no enabled mods.
 * @param Test Receives an error if the subsystem cannot be prepared.
 * @param World Fixture that owns the target World.
 * @param Policy Preparation policy whose enabled package set is emptied.
 * @return The ready subsystem or nullptr if setup fails.
 */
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
