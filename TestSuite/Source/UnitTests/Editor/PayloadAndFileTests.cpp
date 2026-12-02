// Copyright (c) 2026 Nelaric Contributors
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "ModDirectoryWatcher.h"
#include "ModExtensionPayload.h"
#include "ModTestSave.h"
#include "ModTestTypes.h"

namespace Mod::Tests
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnitPayloadProjectionTest,
                                 "Nelaric.TestSuite.Runtime.UnitTests.Editor.Payload.PayloadProjection",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnitPayloadProjectionTest::RunTest(const FString&)
{
	FModTestPayload Original;
	Original.Count = 31;
	Original.Amount = 12.5;
	auto Payload = Extension::FPayload::FromStruct(Original);
	Original.Count = -1;
	TestEqual(TEXT("Payload owns its reflected struct copy"), Payload.GetStruct().Get<FModTestPayload>().Count, 31);
	TestEqual(TEXT("Preserve the second field"), Payload.GetStruct().Get<FModTestPayload>().Amount, 12.5);
	const FString Layout = TEXT("{Count:IntProperty;Amount:DoubleProperty;}");
	TestEqual(TEXT("Supported reflected field schema"),
	          Extension::DescribePayloadStruct(*FModTestPayload::StaticStruct()), Layout);
	Extension::FPayloadType Type;
	Type.Struct = FSoftObjectPath(FModTestPayload::StaticStruct());
	Type.Layout = Layout;
	Type.BlueprintType = TEXT("ModExtensionPayload_Test");
	TestTrue(TEXT("Exact host layout validates"), Type.Prepare());
	TestTrue(TEXT("Owned payload matches its declared script struct"), Type.Matches(Payload, nullptr));
	TestFalse(TEXT("Empty payload cannot masquerade as the declared struct"), Type.Matches({}, nullptr));
	Extension::FPayloadType Wrong;
	Wrong.Struct = Type.Struct;
	Wrong.Layout = TEXT("{Count:DoubleProperty;Amount:IntProperty;}");
	Wrong.BlueprintType = Type.BlueprintType;
	return TestFalse(TEXT("A mismatched reflected ABI layout is rejected"), Wrong.Prepare());
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnitDirectoryWatcherTest,
                                 "Nelaric.TestSuite.Runtime.UnitTests.Editor.Files.DirectoryWatcher",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnitDirectoryWatcherTest::RunTest(const FString&)
{
	const FString Directory = FPaths::CreateTempFilename(*FPaths::ProjectSavedDir(), TEXT("TestSuiteWatch-"), TEXT(""));
	auto& Files = IFileManager::Get();
	if (!TestTrue(TEXT("Create temporary watched directory"), Files.MakeDirectory(*Directory, true)))
	{
		return false;
	}
	const FString Name = TEXT("Probe.mod");
	const FString Path = Directory / Name;
	ON_SCOPE_EXIT
	{
		Files.Delete(*Path);
		Files.DeleteDirectory(*Directory);
	};
	IO::FDirectoryWatcher Watch;
	if (!TestTrue(TEXT("Start the native directory watcher"),
	              Watch.Start(FPaths::ConvertRelativePathToFull(Directory))))
	{
		return false;
	}
	const auto WaitForChange = [&]
	{
		const double Deadline = FPlatformTime::Seconds() + 2;
		while (FPlatformTime::Seconds() < Deadline)
		{
			const auto Changes = Watch.ReadChanges();
			if (Changes.Names.Contains(Name) || Changes.bRescan)
			{
				return true;
			}
			FPlatformProcess::SleepNoStats(0.001f);
		}
		return false;
	};
	if (!TestTrue(TEXT("Create a physical entry"), FFileHelper::SaveStringToFile(TEXT("probe"), *Path)) ||
	    !TestTrue(TEXT("Native watch observes the created entry"), WaitForChange()))
	{
		return false;
	}
	TestTrue(TEXT("Created entry exists"), Files.FileExists(*Path));
	TestTrue(TEXT("Remove the watched entry"), Files.Delete(*Path));
	TestTrue(TEXT("Native watch observes entry removal"), WaitForChange());
	TestFalse(TEXT("Deleted entry is absent"), Files.FileExists(*Path));
	Watch.Stop();
	TestFalse(TEXT("Stop releases the native watch"), Watch.IsActive());
	const auto Changes = Watch.ReadChanges();
	return TestTrue(TEXT("Stopped watch retains no active notifications"), Changes.Names.IsEmpty() && !Changes.bRescan);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnitSaveSerializationTest,
                                 "Nelaric.TestSuite.Runtime.UnitTests.Editor.Save.SaveSerialization",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnitSaveSerializationTest::RunTest(const FString&)
{
	const auto Source = SaveSnapshot();
	FTestSaveFile File;
	FString Error;
	if (!Extension::FModExtensionSave::WriteNewFile(File.Path, Source, Error))
	{
		AddError(Error);
		return false;
	}
	TArray<uint8> OnDisk;
	if (!TestTrue(TEXT("Read serialized bytes"), FFileHelper::LoadFileToArray(OnDisk, *File.Path)) ||
	    !TestTrue(TEXT("Save contains an envelope and payload"), OnDisk.Num() > Source.GameData.Num() + 8))
	{
		return false;
	}
	return TestTrue(TEXT("The format retains zeroes and non-ASCII bytes in the opaque payload"),
	                FMemory::Memcmp(OnDisk.GetData() + OnDisk.Num() - Source.GameData.Num(), Source.GameData.GetData(),
	                                Source.GameData.Num()) == 0);
}

} // namespace Mod::Tests

#endif
