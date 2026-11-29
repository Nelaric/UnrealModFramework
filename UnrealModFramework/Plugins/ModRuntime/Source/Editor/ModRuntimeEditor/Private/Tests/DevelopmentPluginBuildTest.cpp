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
	const FString Platform(TEXT("win"));
#elif PLATFORM_MAC
	const FString Suffix;
	const FString Platform(TEXT("mac"));
#else
	const FString Suffix;
	const FString Platform(TEXT("linux"));
#endif
	const FString Architecture(PLATFORM_CPU_ARM_FAMILY ? TEXT("arm64") : TEXT("x64"));
	const FString Engine = Root / TEXT("Game Engine");
	const FString Plugin = Root / TEXT("ModRuntime");
	const FString Saved = Root / TEXT("Saved");
	const FString SdkTool = Plugin / TEXT("Tools/build/ModSDKTool") / (TEXT("ModSDKTool") + Suffix);
	const FString BuildTool = Plugin / TEXT("Tools/build/ModBuildTool") / (TEXT("ModBuildTool") + Suffix);
	const FString AutomationTool = Engine / TEXT("Binaries/DotNET/AutomationTool/AutomationTool.dll");
	const FString Modules =
	    FModuleManifest::GetFileName(Engine / TEXT("Binaries") / FPlatformProcess::GetBinariesSubdirectory(), false);
	const FString DotnetExecutable = TEXT("dotnet") + Suffix;
	const FString BundledDotnet =
	    Engine / TEXT("Binaries/ThirdParty/DotNet/8.0.300") / (Platform + TEXT("-") + Architecture) / DotnetExecutable;
	const FString SystemDotnetRoot = Root / TEXT("System Dotnet");
	const FString SystemDotnet = SystemDotnetRoot / DotnetExecutable;
	for (const FString* Path : {&SdkTool, &BuildTool, &AutomationTool, &Modules, &BundledDotnet, &SystemDotnet})
	{
		if (!Files.MakeDirectory(*FPaths::GetPath(*Path), true) ||
		    !FFileHelper::SaveStringToFile(TEXT("Fixture"), **Path))
		{
			AddError(FString::Printf(TEXT("Could not write the fixture file %s"), **Path));
			return false;
		}
	}

	FDevelopmentPluginBuild Build;
	FText Error;
	if (!TestTrue(TEXT("The editor can prepare a standalone build with bundled .NET"),
	              FDevelopmentPluginBuild::TryPrepare(Plugin, Engine, Saved, {}, Build, Error)))
	{
		AddError(Error.ToString());
		return false;
	}
	TestEqual(TEXT("Uses MDT from ModRuntime"), Build.Executable, SdkTool);
	const FString Package = Saved / TEXT("ModTools/EditorPlugins/ModDevelopmentSDKEditor");
	TestEqual(TEXT("Uses the fixed package directory"), Build.PackageDirectory, Package);

	const TCHAR* Cursor = *Build.Arguments;
	TArray<FString> Arguments;
	FString Argument;
	while (FParse::Token(Cursor, Argument, false))
	{
		Arguments.Add(Argument);
	}
	const TArray<FString> Expected{TEXT("build-editor"),
	                               TEXT("--package"),
	                               Build.PackageDirectory,
	                               TEXT("--dotnet"),
	                               BundledDotnet,
	                               TEXT("--automation-tool"),
	                               AutomationTool,
	                               TEXT("--editor-modules"),
	                               Modules,
	                               TEXT("--architecture"),
	                               Architecture,
	                               TEXT("--mbt"),
	                               BuildTool};
	TestTrue(TEXT("Passes the required arguments as individual tokens, including paths with spaces"),
	         Arguments == Expected);

	FDevelopmentPluginBuild SecondBuild;
	if (!TestTrue(TEXT("Creates a previous build's directory"), Files.MakeDirectory(*Package, true)))
	{
		return false;
	}
	if (TestTrue(TEXT("The editor can use a configured system .NET SDK"),
	             FDevelopmentPluginBuild::TryPrepare(Plugin, Engine, Saved, SystemDotnetRoot, SecondBuild, Error)))
	{
		TestTrue(TEXT("The system .NET host overrides the bundled host"),
		         SecondBuild.Arguments.Contains(TEXT("--dotnet \"") + SystemDotnet + TEXT("\"")));
		TestEqual(TEXT("Rebuilds target the same directory even when it exists"), SecondBuild.PackageDirectory,
		          Package);
	}
	if (TestTrue(TEXT("Removes the fixture MBT"), Files.Delete(*BuildTool)))
	{
		TestFalse(TEXT("A missing MBT prevents starting the build"),
		          FDevelopmentPluginBuild::TryPrepare(Plugin, Engine, Saved, {}, SecondBuild, Error));
		TestTrue(TEXT("The diagnostic identifies the missing executable"), Error.ToString().Contains(BuildTool));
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
