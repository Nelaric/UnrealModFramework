// Copyright (c) 2026 Nelaric Contributors
#include "DevelopmentPluginBuild.h"

#include "HAL/PlatformMisc.h"
#include "Misc/Paths.h"

#define LOCTEXT_NAMESPACE "ModFrameworkEditorBuild"

namespace Mod::FrameworkEditor
{
bool FDevelopmentPluginBuild::TryPrepare(const FString& PluginDirectory, const FString& EngineDirectory,
                                         const FString& ProjectFile, FDevelopmentPluginBuild& OutBuild, FText& OutError)
{
	if (ProjectFile.IsEmpty() || !FPaths::FileExists(ProjectFile))
	{
		OutError = LOCTEXT("MissingProject", "Open the UE project you want to build the Mod development SDK for.");
		return false;
	}
	const FString Project = FPaths::ConvertRelativePathToFull(ProjectFile);
	FString Engine = FPaths::ConvertRelativePathToFull(EngineDirectory);
	FPaths::NormalizeDirectoryName(Engine);
	const FString Tools = FPaths::ConvertRelativePathToFull(PluginDirectory) / TEXT("Tools");
	const FString* Paths[] = {&Project, &Engine, &Tools};
	for (const FString* Path : Paths)
	{
		if (Path->Contains(TEXT("\"")) || Path->Contains(TEXT("\r")) || Path->Contains(TEXT("\n")))
		{
			OutError =
			    FText::Format(LOCTEXT("InvalidPath", "Build paths cannot contain double quotes or line breaks.\n{0}"),
			                  FText::FromString(*Path));
			return false;
		}
	}
#if PLATFORM_WINDOWS
	const FString Suffix = TEXT(".exe");
#else
	const FString Suffix;
#endif
	const FString Tool = Tools / (TEXT("build/ModTool/ModTool") + Suffix);
	if (FPaths::FileExists(Tool))
	{
		OutBuild = {Tool,
		            FString::Printf(TEXT("sdk build-author-sdk --engine \"%s\" --project \"%s\""), *Engine, *Project)};
		return true;
	}

#if PLATFORM_WINDOWS
	const FString Script = Tools / TEXT("RunHostTool.bat");
#else
	const FString Script = Tools / TEXT("RunHostTool.sh");
#endif
	if (!FPaths::FileExists(Script))
	{
		OutError = FText::Format(LOCTEXT("MissingTools", "Could not find the ModFramework tools or setup script.\n{0}"),
		                         FText::FromString(Tools));
		return false;
	}
#if PLATFORM_WINDOWS
	FString Shell = FPlatformMisc::GetEnvironmentVariable(TEXT("ComSpec"));
	if (Shell.IsEmpty())
	{
		Shell = TEXT("cmd.exe");
	}
	FString NativeScript = Script;
	FString NativeProject = Project;
	FString NativeEngine = Engine;
	FPaths::MakePlatformFilename(NativeScript);
	FPaths::MakePlatformFilename(NativeProject);
	FPaths::MakePlatformFilename(NativeEngine);
	// SECURITY: cmd expands percent expressions inside quoted paths.
	// Reject them before preparing an argument string for the shell.
	if (NativeProject.Contains(TEXT("%")) || NativeEngine.Contains(TEXT("%")) || NativeScript.Contains(TEXT("%")))
	{
		OutError = LOCTEXT("CmdPath", "Build paths cannot contain a percent sign during automatic Windows tool setup.");
		return false;
	}
	OutBuild = {
	    Shell, FString::Printf(TEXT("/d /v:off /s /c \"\"%s\" sdk build-author-sdk --project \"%s\" --engine \"%s\"\""),
	                           *NativeScript, *NativeProject, *NativeEngine)};
#else
	OutBuild = {TEXT("/bin/sh"), FString::Printf(TEXT("\"%s\" sdk build-author-sdk --project \"%s\" --engine \"%s\""),
	                                             *Script, *Project, *Engine)};
#endif
	return true;
}
} // namespace Mod::FrameworkEditor

#undef LOCTEXT_NAMESPACE
