// Copyright (c) 2026 Nelaric Contributors
#include "DevelopmentPluginBuild.h"

#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "FileHelpers.h"
#include "Framework/Notifications/NotificationManager.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Interfaces/IPluginManager.h"
#include "Logging/LogMacros.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "Serialization/Archive.h"
#include "Serialization/JsonSerializer.h"
#include "Styling/AppStyle.h"
#include "ToolMenus.h"
#include "Widgets/Notifications/SNotificationList.h"

#define LOCTEXT_NAMESPACE "ModRuntimeEditor"

DEFINE_LOG_CATEGORY_STATIC(LogModRuntimeEditor, Log, All);

namespace Mod::RuntimeEditor
{
namespace
{
void Notify(const FText& Message, SNotificationItem::ECompletionState State, const FString& BuildLog = {},
            const FString& Output = {})
{
	FNotificationInfo Info(Message);
	Info.ExpireDuration = 15.0f;
	if (!BuildLog.IsEmpty())
	{
		Info.HyperlinkText = LOCTEXT("OpenLog", "打开构建日志");
		Info.Hyperlink = FSimpleDelegate::CreateLambda(
		    [BuildLog] { FPlatformProcess::LaunchFileInDefaultExternalApplication(*BuildLog); });
	}
	if (!Output.IsEmpty())
	{
		Info.ButtonDetails.Emplace(
		    LOCTEXT("OpenKit", "打开输出目录"), FText::GetEmpty(),
		    FSimpleDelegate::CreateLambda([Output] { FPlatformProcess::ExploreFolder(*Output); }), State);
	}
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
		if (Notification.IsValid())
		{
			Notification.Pin()->ExpireAndFadeout();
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
		    TEXT("GenerateModDevelopmentPlugin"), LOCTEXT("Generate", "构建 Mod 开发插件"),
		    LOCTEXT("GenerateTip", "为当前游戏构建并验证 Mod 开发套件。"),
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
		FDevelopmentPluginBuild Build;
		FText Error;
		if (!FDevelopmentPluginBuild::TryPrepare(Plugin->GetBaseDir(), FPaths::EngineDir(),
		                                         FPaths::GetProjectFilePath(), Build, Error))
		{
			ReportError(Error);
			return;
		}
		if (!UEditorLoadingAndSavingUtils::SaveDirtyPackagesWithDialog(true, true))
		{
			return;
		}
		LogPath =
		    Build.OutputDirectory / TEXT("Logs") / (FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".log"));
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(LogPath), true);
		Log.Reset(IFileManager::Get().CreateFileWriter(*LogPath));
		if (!Log)
		{
			ReportError(FText::Format(LOCTEXT("LogFailed", "无法写入构建日志 {0}。"), FText::FromString(LogPath)));
			return;
		}

		void* WritePipe = nullptr;
		if (!FPlatformProcess::CreatePipe(ReadPipe, WritePipe))
		{
			FPlatformProcess::ClosePipe(ReadPipe, WritePipe);
			ReadPipe = nullptr;
			Log.Reset();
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

		OutputDirectory = MoveTemp(Build.OutputDirectory);
		bCancelled = false;
		FailureDetail.Reset();
		TickHandle = FTSTicker::GetCoreTicker().AddTicker(
		    FTickerDelegate::CreateRaw(this, &FModRuntimeEditorModule::TickBuild), 0.1f);
		UE_LOG(LogModRuntimeEditor, Display, TEXT("Mod development build started. Log: %s"), *LogPath);
		FNotificationInfo Info(LOCTEXT("Started", "正在构建 Mod 开发套件"));
		Info.bFireAndForget = false;
		Info.bUseThrobber = true;
		Info.HyperlinkText = LOCTEXT("LiveLog", "打开构建日志");
		Info.Hyperlink = FSimpleDelegate::CreateLambda(
		    [Path = LogPath] { FPlatformProcess::LaunchFileInDefaultExternalApplication(*Path); });
		Info.ButtonDetails.Emplace(LOCTEXT("Cancel", "取消"), FText::GetEmpty(),
		                           FSimpleDelegate::CreateRaw(this, &FModRuntimeEditorModule::CancelBuild));
		if (const auto Item = FSlateNotificationManager::Get().AddNotification(Info))
		{
			Item->SetCompletionState(SNotificationItem::CS_Pending);
			Notification = Item;
		}
	}

	void CancelBuild()
	{
		if (Process.IsValid() && FPlatformProcess::IsProcRunning(Process))
		{
			bCancelled = true;
			FPlatformProcess::TerminateProc(Process, true);
		}
	}

	void RecordOutput(const FString& Line)
	{
		const FTCHARToUTF8 Bytes(*(Line + LINE_TERMINATOR));
		Log->Serialize(const_cast<ANSICHAR*>(Bytes.Get()), Bytes.Length());
		Log->Flush();
		UE_LOG(LogModRuntimeEditor, Display, TEXT("%s"), *Line);
		if (FailureDetail.IsEmpty() &&
		    (Line.Contains(TEXT("error:"), ESearchCase::IgnoreCase) || Line.Contains(TEXT("error C"))))
		{
			FailureDetail = Line.Left(280);
		}
		if (Line.StartsWith(TEXT("{")))
		{
			TSharedPtr<FJsonObject> Progress;
			FString Message;
			if (const auto Item = Notification.Pin();
			    Item && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Line), Progress) && Progress &&
			    Progress->GetStringField(TEXT("format")) == TEXT("UMF.SdkProgress") &&
			    Progress->TryGetStringField(TEXT("message"), Message))
			{
				Item->SetSubText(FText::FromString(Message));
			}
		}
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
			RecordOutput(Line);
		}
		if (!PendingOutput.IsEmpty() && (!bRunning || PendingOutput.Len() > 32768))
		{
			RecordOutput(PendingOutput);
			PendingOutput.Reset();
		}
		if (bRunning)
		{
			return true;
		}

		int32 ExitCode = INDEX_NONE;
		FString ResultText, Bundle;
		TSharedPtr<FJsonObject> Result;
		const bool bSucceeded = FPlatformProcess::GetProcReturnCode(Process, &ExitCode) && ExitCode == 0 &&
		                        FFileHelper::LoadFileToString(ResultText, *(OutputDirectory / TEXT("Result.json"))) &&
		                        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(ResultText), Result) &&
		                        Result.IsValid() && Result->TryGetStringField(TEXT("bundle"), Bundle) &&
		                        FPaths::FileExists(Bundle / TEXT("Manifest.json"));
		CloseProcess();
		TickHandle.Reset();
		if (const auto Item = Notification.Pin())
		{
			Item->ExpireAndFadeout();
		}
		Notification.Reset();
		if (bCancelled)
		{
			Notify(LOCTEXT("Cancelled", "已取消 Mod 开发套件构建。"), SNotificationItem::CS_None, LogPath);
		}
		else if (bSucceeded)
		{
			UE_LOG(LogModRuntimeEditor, Display, TEXT("Mod development kit published at %s"), *Bundle);
			Notify(LOCTEXT("Succeeded", "Mod 开发套件已构建并验证。"), SNotificationItem::CS_Success, LogPath, Bundle);
		}
		else
		{
			UE_LOG(LogModRuntimeEditor, Error, TEXT("Mod development kit build failed (exit code %d). Log: %s"),
			       ExitCode, *LogPath);
			const FText Message = FailureDetail.IsEmpty()
			                          ? LOCTEXT("Failed", "Mod 开发套件构建失败。")
			                          : FText::Format(LOCTEXT("FailedWithDetail", "Mod 开发套件构建失败。\n{0}"),
			                                          FText::FromString(FailureDetail));
			Notify(Message, SNotificationItem::CS_Fail, LogPath);
		}
		OutputDirectory.Reset();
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
		Log.Reset();
	}

	FProcHandle Process;
	void* ReadPipe = nullptr;
	FTSTicker::FDelegateHandle TickHandle;
	TUniquePtr<FArchive> Log;
	TWeakPtr<SNotificationItem> Notification;
	FString OutputDirectory;
	FString LogPath;
	FString PendingOutput;
	FString FailureDetail;
	bool bCancelled = false;
};
} // namespace Mod::RuntimeEditor

IMPLEMENT_MODULE(Mod::RuntimeEditor::FModRuntimeEditorModule, ModRuntimeEditor);

#undef LOCTEXT_NAMESPACE
