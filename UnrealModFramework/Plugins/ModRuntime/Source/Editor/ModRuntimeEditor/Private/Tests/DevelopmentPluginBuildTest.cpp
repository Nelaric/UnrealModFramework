// Copyright (c) 2026 Nelaric Contributors
#include "DevelopmentPluginBuild.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManifest.h"
#include "ToolMenus.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FModDevelopmentPluginBuildTest, "Nelaric.ModRuntime.Editor.DevelopmentPluginBuild",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FModDevelopmentPluginBuildTest::RunTest(const FString&)
{
	using Mod::RuntimeEditor::FDevelopmentPluginBuild;

	const FString Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectIntermediateDir()) /
	                     TEXT("Editor Plugin Test") / FGuid::NewGuid().ToString(EGuidFormats::Digits);
	IFileManager& Files = IFileManager::Get();
	ON_SCOPE_EXIT
	{
		Files.DeleteDirectory(*Root, false, true);
	};

#if PLATFORM_WINDOWS
	const FString Suffix(TEXT(".exe"));
#else
	const FString Suffix;
#endif
	const FString Engine = Root / TEXT("Game Engine");
	const FString Plugin = Root / TEXT("ModRuntime");
	const FString Project = Root / TEXT("Game Project/Example.uproject");
	const FString SdkTool = Plugin / TEXT("Tools/build/ModSDKTool") / (TEXT("ModSDKTool") + Suffix);
	const FString BuildTool = Plugin / TEXT("Tools/build/ModBuildTool") / (TEXT("ModBuildTool") + Suffix);
	const FString HeaderTool = Plugin / TEXT("Tools/build/ModHeaderTool") / (TEXT("ModHeaderTool") + Suffix);
	const FString SourceTool = Plugin / TEXT("Tools/build/ModSourceTool") / (TEXT("ModSourceTool") + Suffix);
	for (const FString* Path : {&SdkTool, &BuildTool, &HeaderTool, &SourceTool, &Project})
	{
		if (!Files.MakeDirectory(*FPaths::GetPath(*Path), true) ||
		    !FFileHelper::SaveStringToFile(TEXT("Fixture"), **Path))
		{
			AddError(FString::Printf(TEXT("Could not write the fixture file %s"), **Path));
			return false;
		}
	}

	const FString Task = Root / TEXT("Saved/ModTools/DevelopmentKit/Tasks/Example Task/Task.json");
	FDevelopmentPluginBuild Build;
	FText Error;
	if (!TestTrue(TEXT("The Editor prepares one project development build"),
	              FDevelopmentPluginBuild::TryPrepare(Plugin, Engine, Project, Task, Build, Error)))
	{
		AddError(Error.ToString());
		return false;
	}
	TestEqual(TEXT("Uses MBT to coordinate the Editor task"), Build.Executable, BuildTool);
	TestEqual(TEXT("Uses MDT from ModRuntime for SDK packaging"), Build.SdkTool, SdkTool);
	TestEqual(TEXT("Uses the project kit directory"), Build.OutputDirectory,
	          FPaths::GetPath(Project) / TEXT("Saved/ModTools/DevelopmentKit"));
	const TCHAR* Cursor = *Build.Arguments;
	TArray<FString> Arguments;
	FString Argument;
	while (FParse::Token(Cursor, Argument, false))
	{
		Arguments.Add(Argument);
	}
	const TArray<FString> Expected{TEXT("editor-sdk-task"), TEXT("--task"), Task};
	TestTrue(TEXT("Passes the project and engine paths as individual tokens"), Arguments == Expected);
	TestFalse(TEXT("Requires an actual project"),
	          FDevelopmentPluginBuild::TryPrepare(Plugin, Engine, {}, Task, Build, Error));
	if (TestTrue(TEXT("Removes the fixture MBT"), Files.Delete(*BuildTool)))
	{
		TestFalse(TEXT("A missing MBT without the preparation script prevents starting the build"),
		          FDevelopmentPluginBuild::TryPrepare(Plugin, Engine, Project, Task, Build, Error));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FModDevelopmentPluginMenuTest, "Nelaric.ModRuntime.Editor.DevelopmentPluginMenu",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FModDevelopmentPluginMenuTest::RunTest(const FString&)
{
	if (!UToolMenus::IsToolMenuUIEnabled())
	{
		AddInfo(TEXT("The Level Editor Tools menu is unavailable in this session."));
		return true;
	}

	UToolMenu* Menu = UToolMenus::Get()->FindMenu(TEXT("LevelEditor.MainMenu.Tools"));
	const FToolMenuSection* Section = Menu ? Menu->FindSection(TEXT("ModRuntime")) : nullptr;
	TestNotNull(TEXT("ModRuntime adds the generate-development-plugin entry to the Level Editor Tools menu"),
	            Section ? Section->FindEntry(TEXT("GenerateModDevelopmentPlugin")) : nullptr);
	return true;
}
#endif
