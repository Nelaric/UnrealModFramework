// Copyright (c) 2026 Nelaric Contributors
#include "BlueprintMetadataExporter.h"
#include "Containers/Ticker.h"
#include "Engine/Blueprint.h"
#include "Engine/Engine.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonSerializer.h"
#include "ToolMenus.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace
{
TSharedPtr<FJsonObject> ReadTask(const FString& File)
{
	FString Text;
	TSharedPtr<FJsonObject> Task;
	if (FFileHelper::LoadFileToString(Text, *File))
	{
		FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Task);
	}
	return Task;
}

FString TaskFolder(const FString& Id)
{
	return FPaths::ProjectSavedDir() / TEXT("ModTools/DevelopmentKit/Tasks") / Id;
}

class FConsentAndExit final : public IAutomationLatentCommand
{
public:
	FConsentAndExit(FAutomationTestBase& Test, FString Folder) : Test(Test), Folder(MoveTemp(Folder))
	{
	}

	bool Update() override
	{
		if (const auto Task = ReadTask(Folder / TEXT("Task.json")))
		{
			const FString Stage = Task->GetStringField(TEXT("stage"));
			if (Stage == TEXT("WaitingForEditorExit"))
			{
				return true; // The automation runner's SoftQuit closes the real Editor.
			}
			if (Stage == TEXT("AwaitingConfirmation") && !bConsented)
			{
				if (!Test.TestEqual(TEXT("Native source changes request an update"),
				                    Task->GetStringField(TEXT("hostState")), FString(TEXT("NeedsBuild"))))
				{
					return true;
				}
				const FString Temporary = Folder / TEXT("Consent.tmp");
				const FString Consent = Folder / TEXT("Consent.json");
				bConsented = FFileHelper::SaveStringToFile(TEXT("{\"accepted\":true}"), *Temporary) &&
				             IFileManager::Get().Move(*Consent, *Temporary, false);
				return !Test.TestTrue(TEXT("Authorizes the update of the disposable test Editor"), bConsented);
			}
			if (Stage == TEXT("Failed") || Stage == TEXT("Cancelled"))
			{
				Test.AddError(Task->GetStringField(TEXT("error")));
				return true;
			}
		}
		if (FPlatformTime::Seconds() > Deadline)
		{
			Test.AddError(TEXT("The Editor update did not reach normal shutdown."));
			return true;
		}
		return false;
	}

private:
	FAutomationTestBase& Test;
	FString Folder;
	double Deadline = FPlatformTime::Seconds() + 180;
	bool bConsented = false;
};

struct FCloseResumedTestEditor
{
	FCloseResumedTestEditor()
	{
		FCoreDelegates::OnFEngineLoopInitComplete.AddLambda(
		    []
		    {
			    FString Id;
			    if (!FParse::Value(FCommandLine::Get(), TEXT("UmfResumeDevelopment="), Id) ||
			        !FPaths::FileExists(TaskFolder(Id) / TEXT("FixtureCloseAfterResume")))
			    {
				    return;
			    }
			    const FString File = TaskFolder(Id) / TEXT("Task.json");
			    FTSTicker::GetCoreTicker().AddTicker(
			        FTickerDelegate::CreateLambda(
			            [File](float)
			            {
				            const auto Task = ReadTask(File);
				            const FString Stage = Task ? Task->GetStringField(TEXT("stage")) : FString();
				            if (Stage == TEXT("Completed") || Stage == TEXT("Failed") || Stage == TEXT("Cancelled"))
				            {
					            GEngine->DeferredCommands.AddUnique(TEXT("Automation SoftQuit"));
					            return false;
				            }
				            return true;
			            }),
			        0.25f);
		    });
	}
};

const FCloseResumedTestEditor CloseResumedTestEditor;

class FWaitForDevelopmentKit final : public IAutomationLatentCommand
{
public:
	FWaitForDevelopmentKit(FAutomationTestBase& Test, FString Directory, TArray<FString> Previous)
	    : Test(Test), Directory(MoveTemp(Directory)), Previous(MoveTemp(Previous)),
	      bExpectCancellation(FParse::Param(FCommandLine::Get(), TEXT("UmfExpectCancelledEditorSdk")))
	{
	}

	bool Update() override
	{
		TArray<FString> Tasks;
		IFileManager::Get().FindFiles(Tasks, *(Directory / TEXT("*")), false, true);
		for (const FString& Id : Tasks)
		{
			if (Previous.Contains(Id))
			{
				continue;
			}
			const FString File = Directory / Id / TEXT("Task.json");
			const auto Task = ReadTask(File);
			if (!Task)
			{
				continue;
			}
			const FString Stage = Task->GetStringField(TEXT("stage"));
			if (Stage == TEXT("Cancelled") && bExpectCancellation)
			{
				Test.TestEqual(TEXT("The stale host was not updated without consent"),
				               Task->GetIntegerField(TEXT("hostUpdates")), 0);
				Test.TestEqual(TEXT("The Editor was not restarted without consent"),
				               Task->GetIntegerField(TEXT("editorRestarts")), 0);
				Test.TestEqual(TEXT("The changed native sources invalidate the Editor evidence"),
				               Task->GetStringField(TEXT("hostState")), FString(TEXT("NeedsBuild")));
				return true;
			}
			if (Stage == TEXT("Failed") || Stage == TEXT("Cancelled"))
			{
				Test.AddError(FString::Printf(TEXT("Editor SDK task %s ended in %s: %s"), *File, *Stage,
				                              *Task->GetStringField(TEXT("error"))));
				return true;
			}
			if (Stage == TEXT("Completed"))
			{
				Test.TestFalse(TEXT("The stale host should have required confirmation"), bExpectCancellation);
				Test.TestEqual(TEXT("A current Editor needs no host build"), Task->GetIntegerField(TEXT("hostUpdates")),
				               0);
				Test.TestEqual(TEXT("A current Editor needs no restart"), Task->GetIntegerField(TEXT("editorRestarts")),
				               0);
				return true;
			}
		}
		if (FPlatformTime::Seconds() >= Deadline)
		{
			Test.AddError(TEXT("Timed out waiting for the in-process Editor SDK task."));
			return true;
		}
		return false;
	}

private:
	FAutomationTestBase& Test;
	FString Directory;
	TArray<FString> Previous;
	bool bExpectCancellation;
	const double Deadline = FPlatformTime::Seconds() + 3600;
};
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FZeroConfigEditorSdkTest, "Nelaric.ZeroConfigHost.EditorSdk",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FZeroConfigEditorSdkTest::RunTest(const FString&)
{
	UToolMenu* Menu = UToolMenus::Get()->FindMenu(TEXT("LevelEditor.MainMenu.Tools"));
	FToolMenuSection* Section = Menu ? Menu->FindSection(TEXT("ModRuntime")) : nullptr;
	FToolMenuEntry* Entry = Section ? Section->FindEntry(TEXT("GenerateModDevelopmentPlugin")) : nullptr;
	const FString Directory = FPaths::ProjectSavedDir() / TEXT("ModTools/DevelopmentKit/Tasks");
	TArray<FString> Tasks;
	IFileManager::Get().FindFiles(Tasks, *(Directory / TEXT("*")), false, true);
	if (!TestTrue(TEXT("Executes the registered Editor SDK menu action"),
	              Entry && Entry->TryExecuteToolUIAction(FToolMenuContext())))
	{
		return false;
	}
	FAutomationTestFramework::Get().EnqueueLatentCommand(
	    MakeShared<FWaitForDevelopmentKit>(*this, Directory, MoveTemp(Tasks)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FZeroConfigEditorUpdateTest, "Nelaric.ZeroConfigHost.ConsentAndClose",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FZeroConfigEditorUpdateTest::RunTest(const FString&)
{
	FString Id;
	if (!FParse::Value(FCommandLine::Get(), TEXT("UmfFixtureTask="), Id))
	{
		AddError(TEXT("Expected a disposable Editor SDK test task ID."));
		return false;
	}
	FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FConsentAndExit>(*this, TaskFolder(Id)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FZeroConfigDirtyBlueprintTest, "Nelaric.ZeroConfigHost.DirtyBlueprint",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FZeroConfigDirtyBlueprintTest::RunTest(const FString&)
{
	auto* Blueprint =
	    LoadObject<UBlueprint>(nullptr, TEXT("/Game/Blueprints/BP_ZeroConfigExports.BP_ZeroConfigExports"));
	if (!TestNotNull(TEXT("Loads the saved Blueprint fixture"), Blueprint))
	{
		return false;
	}
	UPackage* Package = Blueprint->GetOutermost();
	const bool bWasDirty = Package->IsDirty();
	Package->SetDirtyFlag(true);
	ON_SCOPE_EXIT
	{
		Package->SetDirtyFlag(bWasDirty);
	};
	FString Message;
	const FString Snapshot = FPaths::ProjectSavedDir() / TEXT("DirtyBlueprintSnapshot.json");
	TestFalse(TEXT("The live exporter rejects an unsaved package"),
	          Mod::ExportCodeGenerator::FBlueprintMetadataExporter::Export(Snapshot, {}, Message));
	TestTrue(TEXT("The failure identifies the dirty package"), Message.Contains(Package->GetName()));
	TestFalse(TEXT("No snapshot was emitted"), FPaths::FileExists(Snapshot));
	return true;
}
#endif
