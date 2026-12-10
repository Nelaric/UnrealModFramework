// Copyright (c) 2026 Nelaric Contributors
#include "DevelopmentPluginBuild.h"

#include "HAL/PlatformMisc.h"
#include "Misc/Paths.h"

#define LOCTEXT_NAMESPACE "ModRuntimeEditorBuild"

namespace Mod::RuntimeEditor
{
bool FDevelopmentPluginBuild::TryPrepare(const FString& PluginDirectory, const FString& EngineDirectory,
                                         const FString& ProjectFile, FDevelopmentPluginBuild& OutBuild, FText& OutError)
{
	if (ProjectFile.IsEmpty() || !FPaths::FileExists(ProjectFile))
	{
		OutError = LOCTEXT("MissingProject", "请先打开需要构建 Mod 开发 SDK 的 UE 工程。");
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
			    FText::Format(LOCTEXT("InvalidPath", "构建路径不能包含双引号或换行符。{0}"), FText::FromString(*Path));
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
	const FString MDT = Tools / (TEXT("build/ModSDKTool/ModSDKTool") + Suffix);
	const FString MBT = Tools / (TEXT("build/ModBuildTool/ModBuildTool") + Suffix);
	const FString MHT = Tools / (TEXT("build/ModHeaderTool/ModHeaderTool") + Suffix);
	const FString MST = Tools / (TEXT("build/ModSourceTool/ModSourceTool") + Suffix);
	if (FPaths::FileExists(MDT) && FPaths::FileExists(MBT) && FPaths::FileExists(MHT) && FPaths::FileExists(MST))
	{
		OutBuild = {MDT, FString::Printf(TEXT("build-author-sdk --engine \"%s\" --project \"%s\""), *Engine, *Project)};
		return true;
	}
#if PLATFORM_WINDOWS
	const FString Script = Tools / TEXT("RunHostTool.bat");
#else
	const FString Script = Tools / TEXT("RunHostTool.sh");
#endif
	if (!FPaths::FileExists(Script))
	{
		OutError = FText::Format(LOCTEXT("MissingTools", "找不到 ModRuntime 工具和工具准备脚本。{0}"),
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
		OutError = LOCTEXT("CmdPath", "自动准备 Windows 工具时，构建路径不能包含百分号。");
		return false;
	}
	OutBuild = {Shell, FString::Printf(TEXT("/d /v:off /s /c \"\"%s\" build-author-sdk \"%s\" \"%s\"\""), *NativeScript,
	                                   *NativeProject, *NativeEngine)};
#else
	OutBuild = {TEXT("/bin/sh"),
	            FString::Printf(TEXT("\"%s\" build-author-sdk \"%s\" \"%s\""), *Script, *Project, *Engine)};
#endif
	return true;
}
} // namespace Mod::RuntimeEditor

#undef LOCTEXT_NAMESPACE
