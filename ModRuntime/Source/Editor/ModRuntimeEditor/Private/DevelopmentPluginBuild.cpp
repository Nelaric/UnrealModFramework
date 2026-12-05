// Copyright (c) 2026 Nelaric Contributors
#include "DevelopmentPluginBuild.h"

#include "HAL/PlatformMisc.h"
#include "Misc/Paths.h"

#define LOCTEXT_NAMESPACE "ModRuntimeEditorBuild"

namespace Mod::RuntimeEditor
{
bool FDevelopmentPluginBuild::TryPrepare(const FString& PluginDirectory, const FString& EngineDirectory,
                                         const FString& ProjectFile, const FString& TaskFile,
                                         FDevelopmentPluginBuild& OutBuild, FText& OutError)
{
	if (ProjectFile.IsEmpty() || !FPaths::FileExists(ProjectFile))
	{
		OutError = LOCTEXT("MissingProject", "请先打开需要构建 Mod 开发 SDK 的 UE 工程。");
		return false;
	}
	const FString Project = FPaths::ConvertRelativePathToFull(ProjectFile);
	const FString Engine = FPaths::ConvertRelativePathToFull(EngineDirectory);
	const FString Tools = FPaths::ConvertRelativePathToFull(PluginDirectory) / TEXT("Tools");
	for (const FString* Path : {&Project, &Engine, &Tools, &TaskFile})
	{
		if (Path->Contains(TEXT("\"")) || Path->Contains(TEXT("\r")) || Path->Contains(TEXT("\n")))
		{
			OutError =
			    FText::Format(LOCTEXT("InvalidPath", "构建路径不能包含双引号或换行符。{0}"), FText::FromString(*Path));
			return false;
		}
	}
	const FString Output = FPaths::GetPath(Project) / TEXT("Saved/ModTools/DevelopmentSDK");
#if PLATFORM_WINDOWS
	const FString Suffix = TEXT(".exe");
#else
	const FString Suffix;
#endif
	const FString MDT = Tools / (TEXT("build/ModSDKTool/ModSDKTool") + Suffix);
	const FString MBT = Tools / (TEXT("build/ModBuildTool/ModBuildTool") + Suffix);
	const FString MHT = Tools / (TEXT("build/ModHeaderTool/ModHeaderTool") + Suffix);
	const FString MST = Tools / (TEXT("build/ModSourceTool/ModSourceTool") + Suffix);
	if (FPaths::FileExists(MDT) && FPaths::FileExists(MBT) && FPaths::FileExists(MHT) && FPaths::FileExists(MST))
	{
		OutBuild = {MBT, FString::Printf(TEXT("editor-sdk-task --task \"%s\""), *TaskFile), Output, MDT};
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
	FString NativeTask = TaskFile;
	FString NativeScript = Script;
	FPaths::MakePlatformFilename(NativeTask);
	FPaths::MakePlatformFilename(NativeScript);
	if (NativeTask.Contains(TEXT("%")) || NativeScript.Contains(TEXT("%")))
	{
		OutError = LOCTEXT("CmdPath", "自动准备 Windows 工具时，构建路径不能包含百分号。");
		return false;
	}
	OutBuild = {Shell,
	            FString::Printf(TEXT("/d /v:off /s /c \"\"%s\" editor-sdk-task \"%s\"\""), *NativeScript, *NativeTask),
	            Output, MDT};
#else
	OutBuild = {TEXT("/bin/sh"), FString::Printf(TEXT("\"%s\" editor-sdk-task \"%s\""), *Script, *TaskFile), Output,
	            MDT};
#endif
	return true;
}
} // namespace Mod::RuntimeEditor

#undef LOCTEXT_NAMESPACE
