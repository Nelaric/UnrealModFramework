// Copyright (c) 2026 Nelaric Contributors
#include "DevelopmentPluginBuild.h"

#include "Containers/Ticker.h"
#include "Framework/Notifications/NotificationManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "Interfaces/IPluginManager.h"
#include "Logging/LogMacros.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "Styling/AppStyle.h"
#include "ToolMenus.h"
#include "Widgets/Notifications/SNotificationList.h"

#define LOCTEXT_NAMESPACE "ModRuntimeEditor"

DEFINE_LOG_CATEGORY_STATIC(LogModRuntimeEditor, Log, All);

namespace Mod::RuntimeEditor
{
namespace
{
void Notify(const FText& Message, SNotificationItem::ECompletionState State)
{
	FNotificationInfo Info(Message);
	Info.ExpireDuration = 6.0f;
	if (const TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info))
	{
		Item->SetCompletionState(State);
	}
}

void ReportError(const FText& Message)
{
	UE_LOG(LogModRuntimeEditor, Error, TEXT("%s"), *Message.ToString());
	Notify(Message, SNotificationItem::CS_Fail);
}
} // namespace

class FModRuntimeEditorModule final : public IModuleInterface
{
public:
	void StartupModule() override
	{
		if (!IsRunningCommandlet())
		{
			UToolMenus::RegisterStartupCallback(
			    FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FModRuntimeEditorModule::RegisterMenus));
		}
	}

	void ShutdownModule() override
	{
		UToolMenus::UnRegisterStartupCallback(this);
		UToolMenus::UnregisterOwner(this);
		FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
		if (Process.IsValid() && FPlatformProcess::IsProcRunning(Process))
		{
			FPlatformProcess::TerminateProc(Process, true);
		}
		CloseProcess();
	}

private:
	void RegisterMenus()
	{
		FToolMenuOwnerScoped Owner(this);
		UToolMenu* Menu = UToolMenus::Get()->ExtendMenu(TEXT("LevelEditor.MainMenu.Tools"));
		FToolMenuSection& Section = Menu->FindOrAddSection(TEXT("ModRuntime"), LOCTEXT("Section", "Mod Runtime"));
		Section.AddMenuEntry(
		    TEXT("GenerateModDevelopmentPlugin"), LOCTEXT("Generate", "生成 Mod 开发插件"),
		    LOCTEXT("GenerateTip", "为当前 UE 编辑器构建可安装到 Mod 工程的开发插件。"),
		    FSlateIcon(FAppStyle::GetAppStyleSetName(), TEXT("Icons.Build")),
		    FToolUIAction(
		        FToolMenuExecuteAction::CreateRaw(this, &FModRuntimeEditorModule::StartBuild),
		        FToolMenuCanExecuteAction::CreateLambda([this](const FToolMenuContext&) { return !Process.IsValid(); }),
		        FToolMenuGetActionCheckState()));
	}

	void StartBuild(const FToolMenuContext&)
	{
		if (Process.IsValid())
		{
			return;
		}
		const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("ModRuntime"));
		if (!Plugin.IsValid())
		{
			ReportError(LOCTEXT("MissingPlugin", "找不到 ModRuntime 插件目录。"));
			return;
		}
		TOptional<FString> SystemDotnetRoot;
		if (FPlatformMisc::GetEnvironmentVariable(TEXT("UE_USE_SYSTEM_DOTNET")) == TEXT("1"))
		{
			SystemDotnetRoot = FPlatformMisc::GetEnvironmentVariable(TEXT("DOTNET_ROOT"));
		}
		FDevelopmentPluginBuild Build;
		FText Error;
		if (!FDevelopmentPluginBuild::TryPrepare(Plugin->GetBaseDir(), FPaths::EngineDir(), FPaths::ProjectSavedDir(),
		                                         SystemDotnetRoot, Build, Error))
		{
			ReportError(Error);
			return;
		}

		void* WritePipe = nullptr;
		if (!FPlatformProcess::CreatePipe(ReadPipe, WritePipe))
		{
			FPlatformProcess::ClosePipe(ReadPipe, WritePipe);
			ReadPipe = nullptr;
			ReportError(LOCTEXT("PipeFailed", "无法读取 ModSDKTool 的输出。"));
			return;
		}
		const FString WorkingDirectory = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
		Process = FPlatformProcess::CreateProc(*Build.Executable, *Build.Arguments, false, true, true, nullptr, 0,
		                                       *WorkingDirectory, WritePipe, nullptr, WritePipe);
		FPlatformProcess::ClosePipe(nullptr, WritePipe);
		if (!Process.IsValid())
		{
			CloseProcess();
			ReportError(FText::Format(LOCTEXT("LaunchFailed", "无法启动 ModSDKTool。{0}"),
			                          FText::FromString(Build.Executable)));
			return;
		}

		PackageDirectory = MoveTemp(Build.PackageDirectory);
		TickHandle = FTSTicker::GetCoreTicker().AddTicker(
		    FTickerDelegate::CreateRaw(this, &FModRuntimeEditorModule::TickBuild), 0.1f);
		UE_LOG(LogModRuntimeEditor, Display, TEXT("ModSDKTool build-editor started. Output: %s"), *PackageDirectory);
		Notify(LOCTEXT("Started", "正在生成 Mod 开发插件。进度见输出日志。"), SNotificationItem::CS_None);
	}

	bool TickBuild(float)
	{
		PendingOutput += FPlatformProcess::ReadPipe(ReadPipe);
		const bool bRunning = FPlatformProcess::IsProcRunning(Process);
		if (!bRunning)
		{
			PendingOutput += FPlatformProcess::ReadPipe(ReadPipe);
		}
		FString Line;
		while (PendingOutput.Split(TEXT("\n"), &Line, &PendingOutput))
		{
			Line.TrimEndInline();
			UE_LOG(LogModRuntimeEditor, Display, TEXT("%s"), *Line);
		}
		if (!PendingOutput.IsEmpty() && (!bRunning || PendingOutput.Len() > 32768))
		{
			UE_LOG(LogModRuntimeEditor, Display, TEXT("%s"), *PendingOutput);
			PendingOutput.Reset();
		}
		if (bRunning)
		{
			return true;
		}

		int32 ExitCode = INDEX_NONE;
		const bool bSucceeded = FPlatformProcess::GetProcReturnCode(Process, &ExitCode) && ExitCode == 0 &&
		                        FPaths::FileExists(PackageDirectory / TEXT("ModDevelopmentSDKEditor.uplugin"));
		CloseProcess();
		TickHandle.Reset();
		if (bSucceeded)
		{
			UE_LOG(LogModRuntimeEditor, Display, TEXT("Mod development plugin published at %s"), *PackageDirectory);
			Notify(LOCTEXT("Succeeded", "Mod 开发插件已生成。输出目录见输出日志。"), SNotificationItem::CS_Success);
		}
		else
		{
			UE_LOG(LogModRuntimeEditor, Error, TEXT("ModSDKTool build-editor did not publish %s (exit code %d)."),
			       *PackageDirectory, ExitCode);
			Notify(LOCTEXT("Failed", "Mod 开发插件生成失败。详情见输出日志。"), SNotificationItem::CS_Fail);
		}
		PackageDirectory.Reset();
		return false;
	}

	void CloseProcess()
	{
		if (Process.IsValid())
		{
			FPlatformProcess::CloseProc(Process);
			Process.Reset();
		}
		if (ReadPipe)
		{
			FPlatformProcess::ClosePipe(ReadPipe, nullptr);
			ReadPipe = nullptr;
		}
		PendingOutput.Reset();
	}

	FProcHandle Process;
	void* ReadPipe = nullptr;
	FTSTicker::FDelegateHandle TickHandle;
	FString PackageDirectory;
	FString PendingOutput;
};
} // namespace Mod::RuntimeEditor

IMPLEMENT_MODULE(Mod::RuntimeEditor::FModRuntimeEditorModule, ModRuntimeEditor);

#undef LOCTEXT_NAMESPACE
