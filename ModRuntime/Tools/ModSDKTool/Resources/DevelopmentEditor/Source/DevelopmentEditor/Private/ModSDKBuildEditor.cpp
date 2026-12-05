// Copyright (c) 2026 Nelaric Contributors
#include "ModSDKBuildEditor.h"

#include "DesktopPlatformModule.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "IDesktopPlatform.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Styling/AppStyle.h"
#include "ToolMenus.h"
#include "Widgets/Notifications/SNotificationList.h"

#define LOCTEXT_NAMESPACE "ModSDKBuildEditor"

DEFINE_LOG_CATEGORY_STATIC(LogModSDKBuild, Log, All);

namespace Mod::Editor
{
FModSDKBuildEditor::~FModSDKBuildEditor()
{
	UToolMenus::UnRegisterStartupCallback(this);
	UToolMenus::UnregisterOwner(this);
	if (TickHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
	}
	if (Process.IsValid())
	{
		FPlatformProcess::TerminateProc(Process, true);
		CloseProcess();
	}
}

void FModSDKBuildEditor::Startup()
{
	if (!IsRunningCommandlet())
	{
		UToolMenus::RegisterStartupCallback(
		    FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FModSDKBuildEditor::RegisterMenus));
	}
}

void FModSDKBuildEditor::RegisterMenus()
{
	FToolMenuOwnerScoped Owner(this);
	UToolMenu* Menu = UToolMenus::Get()->ExtendMenu(TEXT("LevelEditor.MainMenu.Tools"));
	FToolMenuSection& Section = Menu->FindOrAddSection(TEXT("ModSDK"), LOCTEXT("Section", "Mod SDK"));
	Section.AddMenuEntry(TEXT("PlanModSDK"), LOCTEXT("Plan", "Plan Mod SDK..."),
	                     LOCTEXT("PlanTip", "Read a game project's SDK inputs and inspect its build plan."),
	                     FSlateIcon(FAppStyle::GetAppStyleSetName(), TEXT("Icons.Search")),
	                     FUIAction(FExecuteAction::CreateLambda([this] { Start(TEXT("plan")); }),
	                               FCanExecuteAction::CreateLambda([this] { return !Process.IsValid(); })));
	Section.AddMenuEntry(TEXT("BuildModSDK"), LOCTEXT("Build", "Build Mod SDK..."),
	                     LOCTEXT("BuildTip", "Build the declared SDK and independent development plugin."),
	                     FSlateIcon(FAppStyle::GetAppStyleSetName(), TEXT("Icons.Build")),
	                     FUIAction(FExecuteAction::CreateLambda([this] { Start(TEXT("build")); }),
	                               FCanExecuteAction::CreateLambda([this] { return !Process.IsValid(); })));
	Section.AddMenuEntry(TEXT("CancelModSDK"), LOCTEXT("Cancel", "Cancel Mod SDK task"),
	                     LOCTEXT("CancelTip", "Stop the active SDK tool and its child processes."), FSlateIcon(),
	                     FUIAction(FExecuteAction::CreateRaw(this, &FModSDKBuildEditor::Cancel),
	                               FCanExecuteAction::CreateLambda([this] { return Process.IsValid(); })));
}

bool FModSDKBuildEditor::ChooseFile(const FString& Title, const FString& Filter, FString& OutFile) const
{
	IDesktopPlatform* Desktop = FDesktopPlatformModule::Get();
	if (!Desktop)
	{
		return false;
	}
	TArray<FString> Files;
	if (!Desktop->OpenFileDialog(FSlateApplication::Get().FindBestParentWindowHandleForDialogs(nullptr), Title,
	                             FPaths::ProjectDir(), FString(), Filter, EFileDialogFlags::None, Files) ||
	    Files.Num() != 1)
	{
		return false;
	}
	OutFile = FPaths::ConvertRelativePathToFull(Files[0]);
	return true;
}

FString FModSDKBuildEditor::FindExecutable() const
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().GetModuleOwnerPlugin(TEXT("DevelopmentEditor"));
	if (!Plugin)
	{
		return FString();
	}
#if PLATFORM_WINDOWS
	const TCHAR* ExecutableName = TEXT("ModSDKTool.exe");
#else
	const TCHAR* ExecutableName = TEXT("ModSDKTool");
#endif
	const FString Packaged = FPaths::Combine(Plugin->GetBaseDir(), TEXT("Binaries/ThirdParty/ModSDKTool"),
	                                         FPlatformMisc::GetUBTPlatform(), ExecutableName);
	if (FPaths::FileExists(Packaged))
	{
		return FPaths::ConvertRelativePathToFull(Packaged);
	}
	const TSharedPtr<IPlugin> RuntimePlugin = IPluginManager::Get().FindPlugin(TEXT("ModRuntime"));
	if (!RuntimePlugin)
	{
		return FString();
	}
	const FString Local = FPaths::Combine(RuntimePlugin->GetBaseDir(), TEXT("Tools/build/ModSDKTool"), ExecutableName);
	return FPaths::FileExists(Local) ? FPaths::ConvertRelativePathToFull(Local) : FString();
}

void FModSDKBuildEditor::Start(const FString& Command)
{
	if (Process.IsValid())
	{
		return;
	}
	FString Project;
	if (!ChooseFile(LOCTEXT("ChooseGameProject", "Choose a game project").ToString(),
	                TEXT("Unreal Engine project (*.uproject)|*.uproject"), Project))
	{
		return;
	}
	const FString Executable = FindExecutable();
	if (Executable.IsEmpty())
	{
		Notify(LOCTEXT("ToolMissing", "ModSDKTool is missing from the installed development plugin."), false);
		return;
	}
	const FString Results = FPaths::Combine(FPaths::ProjectIntermediateDir(), TEXT("ModTools/ModSDKTool/Results"));
	ResultFile = FPaths::ConvertRelativePathToFull(
	    FPaths::Combine(Results, FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".json")));
	if (!IFileManager::Get().MakeDirectory(*Results, true) || !FPlatformProcess::CreatePipe(ReadPipe, WritePipe) ||
	    !FPlatformProcess::CreatePipe(ResultReadPipe, ResultWritePipe))
	{
		CloseProcess();
		Notify(LOCTEXT("PipeFailed", "Could not prepare the SDK tool task."), false);
		return;
	}
	const FString WorkingDirectory = FPaths::GetPath(Project);
	Process = FPlatformProcess::CreateProc(*Executable, *Command, true, true, true, nullptr, 0, *WorkingDirectory,
	                                       ResultWritePipe, nullptr, WritePipe);
	if (!Process.IsValid())
	{
		CloseProcess();
		Notify(LOCTEXT("LaunchFailed", "Could not start ModSDKTool. See the Output Log."), false);
		return;
	}
	ActiveCommand = Command;
	PendingLog.Reset();
	TickHandle =
	    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FModSDKBuildEditor::Tick), 0.1f);
	UE_LOG(LogModSDKBuild, Display, TEXT("Started SDK %s. Result: %s"), *Command, *ResultFile);
}

bool FModSDKBuildEditor::Tick(float DeltaTime)
{
	(void)DeltaTime;
	PendingLog += FPlatformProcess::ReadPipe(ReadPipe);
	PendingResult += FPlatformProcess::ReadPipe(ResultReadPipe);
	FString Line;
	while (PendingLog.Split(TEXT("\n"), &Line, &PendingLog))
	{
		Line.TrimEndInline();
		UE_LOG(LogModSDKBuild, Display, TEXT("%s"), *Line);
	}
	if (PendingLog.Len() > 32768)
	{
		UE_LOG(LogModSDKBuild, Display, TEXT("%s"), *PendingLog);
		PendingLog.Reset();
	}
	if (FPlatformProcess::IsProcRunning(Process))
	{
		return true;
	}
	PendingLog += FPlatformProcess::ReadPipe(ReadPipe);
	PendingResult += FPlatformProcess::ReadPipe(ResultReadPipe);
	if (!PendingLog.IsEmpty())
	{
		UE_LOG(LogModSDKBuild, Display, TEXT("%s"), *PendingLog);
	}
	int32 ExitCode = 1;
	FPlatformProcess::GetProcReturnCode(Process, &ExitCode);
	UE_LOG(LogModSDKBuild, Display, TEXT("SDK %s finished (%d)."), *ActiveCommand, ExitCode);
	if (!PendingResult.IsEmpty())
	{
		if (FFileHelper::SaveStringToFile(PendingResult, *ResultFile,
		                                  FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
		{
			UE_LOG(LogModSDKBuild, Display, TEXT("SDK result: %s"), *ResultFile);
		}
		else
		{
			UE_LOG(LogModSDKBuild, Warning, TEXT("Could not save SDK result to %s.\n%s"), *ResultFile, *PendingResult);
		}
	}
	CloseProcess();
	TickHandle.Reset();
	Notify(ExitCode == 0 ? LOCTEXT("Completed", "SDK task completed. Read its result for supported capabilities.")
	                     : LOCTEXT("Failed", "SDK task failed. See the Output Log."),
	       ExitCode == 0);
	return false;
}

void FModSDKBuildEditor::Cancel()
{
	if (Process.IsValid())
	{
		if (!FPlatformProcess::IsProcRunning(Process))
		{
			Tick(0.0f);
			return;
		}
		FPlatformProcess::TerminateProc(Process, true);
		FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
		TickHandle.Reset();
		CloseProcess();
		Notify(LOCTEXT("Cancelled", "SDK task cancelled. Check its result before using published artifacts."), false);
	}
}

void FModSDKBuildEditor::CloseProcess()
{
	if (Process.IsValid())
	{
		FPlatformProcess::CloseProc(Process);
		Process.Reset();
	}
	FPlatformProcess::ClosePipe(ReadPipe, WritePipe);
	FPlatformProcess::ClosePipe(ResultReadPipe, ResultWritePipe);
	ReadPipe = nullptr;
	WritePipe = nullptr;
	ResultReadPipe = nullptr;
	ResultWritePipe = nullptr;
	PendingLog.Reset();
	PendingResult.Reset();
}

void FModSDKBuildEditor::Notify(const FText& Message, bool bSuccess) const
{
	FNotificationInfo Info(Message);
	Info.ExpireDuration = 6.0f;
	const TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info);
	if (Item.IsValid())
	{
		Item->SetCompletionState(bSuccess ? SNotificationItem::CS_Success : SNotificationItem::CS_Fail);
	}
}
} // namespace Mod::Editor

#undef LOCTEXT_NAMESPACE
