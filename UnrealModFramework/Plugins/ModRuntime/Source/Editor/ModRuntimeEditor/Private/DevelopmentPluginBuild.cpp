// Copyright (c) 2026 Nelaric Contributors
#include "DevelopmentPluginBuild.h"

#include "Containers/Array.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManifest.h"

#define LOCTEXT_NAMESPACE "ModRuntimeEditorBuild"

namespace Mod::RuntimeEditor
{
namespace
{
#if PLATFORM_WINDOWS
constexpr TCHAR ExecutableSuffix[] = TEXT(".exe");
constexpr TCHAR DotnetPlatform[] = TEXT("win");
#elif PLATFORM_MAC
constexpr TCHAR ExecutableSuffix[] = TEXT("");
constexpr TCHAR DotnetPlatform[] = TEXT("mac");
#else
constexpr TCHAR ExecutableSuffix[] = TEXT("");
constexpr TCHAR DotnetPlatform[] = TEXT("linux");
#endif

#if PLATFORM_CPU_ARM_FAMILY
constexpr TCHAR Architecture[] = TEXT("arm64");
#else
constexpr TCHAR Architecture[] = TEXT("x64");
#endif

FString FindBundledDotnet(const FString& EngineDirectory, const FString& Executable)
{
	const FString Root = EngineDirectory / TEXT("Binaries/ThirdParty/DotNet");
	TArray<FString> Versions;
	IFileManager::Get().FindFiles(Versions, *(Root / TEXT("*")), false, true);
	Versions.Sort([](const FString& Left, const FString& Right) { return Left > Right; });

	TArray<FString> Runtimes{FString(DotnetPlatform) + TEXT("-") + Architecture};
#if PLATFORM_WINDOWS && PLATFORM_CPU_ARM_FAMILY
	Runtimes.Add(TEXT("win-x64"));
#endif
	for (const FString& Runtime : Runtimes)
	{
		for (const FString& Version : Versions)
		{
			const FString Candidate = Root / Version / Runtime / Executable;
			if (FPaths::FileExists(Candidate))
			{
				return Candidate;
			}
		}
	}
	return {};
}
} // namespace

bool FDevelopmentPluginBuild::TryPrepare(const FString& PluginDirectory, const FString& EngineDirectory,
                                         const FString& SavedDirectory, const TOptional<FString>& SystemDotnetRoot,
                                         FDevelopmentPluginBuild& OutBuild, FText& OutError)
{
	const FString ToolDirectory = FPaths::ConvertRelativePathToFull(PluginDirectory) / TEXT("Tools/build");
	const FString ModSdkTool = ToolDirectory / (FString(TEXT("ModSDKTool/ModSDKTool")) + ExecutableSuffix);
	const FString ModBuildTool = ToolDirectory / (FString(TEXT("ModBuildTool/ModBuildTool")) + ExecutableSuffix);
	const FString Engine = FPaths::ConvertRelativePathToFull(EngineDirectory);
	const FString AutomationTool = Engine / TEXT("Binaries/DotNET/AutomationTool/AutomationTool.dll");
	const FString EditorModules =
	    FModuleManifest::GetFileName(Engine / TEXT("Binaries") / FPlatformProcess::GetBinariesSubdirectory(), false);
	for (const FString* Required : {&ModSdkTool, &ModBuildTool, &AutomationTool, &EditorModules})
	{
		if (!FPaths::FileExists(*Required))
		{
			OutError = FText::Format(LOCTEXT("MissingFile", "找不到构建所需文件 {0}。"), FText::FromString(*Required));
			return false;
		}
	}

	const FString DotnetExecutable = FString(TEXT("dotnet")) + ExecutableSuffix;
	FString Dotnet;
	if (SystemDotnetRoot.IsSet())
	{
		const FString& Root = SystemDotnetRoot.GetValue();
		if (!Root.IsEmpty())
		{
			Dotnet = FPaths::ConvertRelativePathToFull(Root) / DotnetExecutable;
		}
		if (!FPaths::FileExists(Dotnet))
		{
			OutError = LOCTEXT("MissingSystemDotnet", "请将 DOTNET_ROOT 指向包含 dotnet 的 .NET SDK 目录。");
			return false;
		}
	}
	else
	{
		Dotnet = FindBundledDotnet(Engine, DotnetExecutable);
		if (Dotnet.IsEmpty())
		{
			OutError = FText::Format(LOCTEXT("MissingBundledDotnet", "在 {0} 中找不到当前架构的 .NET SDK。"),
			                         FText::FromString(Engine / TEXT("Binaries/ThirdParty/DotNet")));
			return false;
		}
	}

	const FString Package =
	    FPaths::ConvertRelativePathToFull(SavedDirectory) / TEXT("ModTools/EditorPlugins/ModDevelopmentSDKEditor");
	const FString* Paths[] = {&Package, &Dotnet, &AutomationTool, &EditorModules, &ModBuildTool, &ModSdkTool};
	for (const FString* Path : Paths)
	{
		if (Path->Contains(TEXT("\"")) || Path->Contains(TEXT("\r")) || Path->Contains(TEXT("\n")))
		{
			OutError =
			    FText::Format(LOCTEXT("InvalidPath", "构建路径不能包含双引号或换行符。{0}"), FText::FromString(*Path));
			return false;
		}
	}

	OutBuild = {ModSdkTool,
	            FString::Printf(TEXT("build-editor --package \"%s\" --dotnet \"%s\" --automation-tool \"%s\" ")
	                                TEXT("--editor-modules \"%s\" --architecture %s --mbt \"%s\""),
	                            *Package, *Dotnet, *AutomationTool, *EditorModules, Architecture, *ModBuildTool),
	            Package};
	return true;
}
} // namespace Mod::RuntimeEditor

#undef LOCTEXT_NAMESPACE
