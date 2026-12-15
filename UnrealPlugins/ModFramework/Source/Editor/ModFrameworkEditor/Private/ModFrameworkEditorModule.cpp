// Copyright (c) 2026 Nelaric Contributors
#include "DevelopmentPluginBuild.h"
#include "LoadedEditorModules.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "BlueprintMetadataExporter.h"
#include "Brushes/SlateImageBrush.h"
#include "Containers/StringConv.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/Engine.h"
#include "FileHelpers.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/UIAction.h"
#include "Framework/Notifications/NotificationManager.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "Interfaces/IMainFrameModule.h"
#include "Interfaces/IPluginManager.h"
#include "ISettingsModule.h"
#include "ISettingsSection.h"
#include "MetadataOptionsExporter.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/MessageDialog.h"
#include "Misc/MonitoredProcess.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "ModProjectSettings.h"
#include "Modules/ModuleManager.h"
#include "OutputLogModule.h"
#include "Serialization/JsonSerializer.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateStyle.h"
#include "Styling/SlateStyleRegistry.h"
#include "ToolMenus.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "Widgets/Notifications/SNotificationList.h"

#define LOCTEXT_NAMESPACE "ModFrameworkEditor"

DEFINE_LOG_CATEGORY_STATIC(LogModFrameworkEditor, Log, All);

namespace Mod::FrameworkEditor
{
namespace
{
FString Absolute(const FString& Path)
{
	FString Result = FPaths::ConvertRelativePathToFull(Path);
	FPaths::NormalizeFilename(Result);
	FPaths::CollapseRelativeDirectories(Result);
	return Result;
}

FString TaskDirectory()
{
	return Absolute(FPaths::ProjectDir()) / TEXT("Intermediate/ModTools/DevelopmentSDK/Tasks");
}

TSharedPtr<FJsonObject> ReadTask(const FString& Path)
{
	using ERead = IPlatformFile::EOpenReadFlags;
	auto Open = FPlatformFileManager::Get().GetPlatformFile().OpenRead(*Path, ERead::AllowDelete);
	if (Open.HasError())
	{
		return nullptr;
	}
	const auto File = Open.StealValue();
	const int64 Size = File->Size();
	if (Size <= 0 || Size > 1024 * 1024)
	{
		return nullptr;
	}
	TArray<uint8> Bytes;
	Bytes.SetNumUninitialized(static_cast<int32>(Size));
	if (!File->Read(Bytes.GetData(), Bytes.Num()))
	{
		return nullptr;
	}
	FString Text;
	FFileHelper::BufferToString(Text, Bytes.GetData(), Bytes.Num());
	TSharedPtr<FJsonObject> Task;
	FString Format;
	double Version = -1;
	if (FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Task) && Task &&
	    Task->TryGetStringField(TEXT("format"), Format) && Format == TEXT("UMF.EditorSdkTask") &&
	    Task->TryGetNumberField(TEXT("schemaVersion"), Version) && Version == 0)
	{
		return Task;
	}
	return nullptr;
}

bool PublishResponse(const FString& File, const TSharedRef<FJsonObject>& Response, bool bReplace = false)
{
	FString Bytes;
	const FString Temporary = File + TEXT(".tmp");
	return FJsonSerializer::Serialize(Response, TJsonWriterFactory<>::Create(&Bytes)) &&
	       FFileHelper::SaveStringToFile(Bytes, *Temporary, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) &&
	       IFileManager::Get().Move(*File, *Temporary, bReplace, false, false, true);
}

bool SavePackages()
{
	if (!UEditorLoadingAndSavingUtils::SaveDirtyPackagesWithDialog(true, true))
	{
		return false;
	}
	TArray<UPackage*> Dirty;
	FEditorFileUtils::GetDirtyWorldPackages(Dirty);
	FEditorFileUtils::GetDirtyContentPackages(Dirty);
	return Dirty.IsEmpty();
}

void OpenBuildLog()
{
	FModuleManager::LoadModuleChecked<FOutputLogModule>(TEXT("OutputLog")).FocusOutputLogAndScrollToEnd();
}

void WriteBuildLogLine(const uint8* Bytes, int32 Length)
{
	if (Length > 0 && Bytes[Length - 1] == '\r')
	{
		--Length;
	}
	if (Length > 0)
	{
		const FUTF8ToTCHAR Line(reinterpret_cast<const ANSICHAR*>(Bytes), Length);
		UE_LOG(LogModFrameworkEditor, Display, TEXT("%.*s"), Line.Length(), Line.Get());
	}
}

void Notify(const FText& Message, SNotificationItem::ECompletionState State, const FString& Log = {},
            const FString& Bundle = {})
{
	FNotificationInfo Info(Message);
	Info.ExpireDuration = 15.0f;
	if (!Log.IsEmpty())
	{
		Info.HyperlinkText = LOCTEXT("OpenLog", "打开构建日志");
		Info.Hyperlink = FSimpleDelegate::CreateStatic(&OpenBuildLog);
	}
	if (!Bundle.IsEmpty())
	{
		Info.ButtonDetails.Emplace(
		    LOCTEXT("OpenSDK", "打开输出目录"), FText::GetEmpty(),
		    FSimpleDelegate::CreateLambda([Bundle] { FPlatformProcess::ExploreFolder(*Bundle); }), State);
	}
	if (const auto Item = FSlateNotificationManager::Get().AddNotification(Info))
	{
		Item->SetCompletionState(State);
	}
}

void ReportError(const FText& Message, const FString& Log = {})
{
	UE_LOG(LogModFrameworkEditor, Error, TEXT("%s"), *Message.ToString());
	Notify(Message, SNotificationItem::CS_Fail, Log);
}
} // namespace

class FModFrameworkEditorModule final : public IModuleInterface
{
public:
	void StartupModule() override
	{
		if (IsRunningCommandlet())
		{
			return;
		}
		RegisterProjectSettings();
		ReloadHandle = FCoreUObjectDelegates::ReloadCompleteDelegate.AddLambda([this](EReloadCompleteReason)
		                                                                       { bReloaded = true; });
		UToolMenus::RegisterStartupCallback(
		    FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FModFrameworkEditorModule::RegisterMenus));

		FString Resume;
		FGuid Id;
		if (FParse::Value(FCommandLine::Get(), TEXT("UmfResumeDevelopment="), Resume) &&
		    FGuid::ParseExact(Resume, EGuidFormats::Digits, Id))
		{
			const FString Relative = Id.ToString(EGuidFormats::Digits).ToLower() / TEXT("Task.json");
			FString File = TaskDirectory() / Relative;
			auto Task = ReadTask(File);
			if (Task)
			{
				const FString Stage = Task->GetStringField(TEXT("stage"));
				if ((Stage == TEXT("RestartingEditor") || Stage == TEXT("WaitingForEditorReady")) &&
				    FPaths::IsSamePath(Task->GetStringField(TEXT("project")), Absolute(FPaths::GetProjectFilePath())))
				{
					BeginMonitoring(File);
				}
			}
		}
	}

	void ShutdownModule() override
	{
		UToolMenus::UnRegisterStartupCallback(this);
		UToolMenus::UnregisterOwner(this);
		if (ToolbarStyle)
		{
			FSlateStyleRegistry::UnRegisterSlateStyle(*ToolbarStyle);
			ToolbarStyle.Reset();
		}
		if (auto* Settings = FModuleManager::GetModulePtr<ISettingsModule>(TEXT("Settings")))
		{
			Settings->UnregisterSettings(TEXT("Project"), TEXT("Plugins"), TEXT("ModFramework"));
		}
		FCoreUObjectDelegates::ReloadCompleteDelegate.Remove(ReloadHandle);
		FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
		FTSTicker::GetCoreTicker().RemoveTicker(AuthorTickHandle);
		AuthorProcess.Reset();
		if (!TaskFile.IsEmpty() && !bRequestedClose)
		{
			CancelBuild();
		}
		ReleaseProcess();
	}

private:
	void RegisterProjectSettings()
	{
		SettingsObject.Reset(NewObject<UModProjectSettings>());
		UModSettingsPage* ProjectSettings = SettingsObject.Get();
		ProjectSettings->LoadSettings();
		auto& Settings = FModuleManager::LoadModuleChecked<ISettingsModule>(TEXT("Settings"));
		if (const auto Section = Settings.RegisterSettings(
		        TEXT("Project"), TEXT("Plugins"), TEXT("ModFramework"), LOCTEXT("Framework", "Mod Framework"),
		        LOCTEXT("ModSettingsTip", "配置 Mod SDK、加载和导出选项。修改保存到 Config/DefaultGameMod.ini。"),
		        ProjectSettings))
		{
			Section->OnSelect().BindUObject(ProjectSettings, &UModSettingsPage::LoadSettings);
			Section->OnSave().BindUObject(ProjectSettings, &UModSettingsPage::SaveSettings);
		}
	}

	void RegisterMenus()
	{
		FToolMenuOwnerScoped Owner(this);
		const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("ModFramework"));
		if (!Plugin)
		{
			ReportError(LOCTEXT("MissingPlugin", "找不到 ModFramework 插件目录。"));
			return;
		}

		ToolbarStyle = MakeUnique<FSlateStyleSet>(TEXT("ModFrameworkEditor"));
		const FString Logo = Plugin->GetBaseDir() / TEXT("Resources/Icon128.png");
		ToolbarStyle->Set(TEXT("Mod.Logo"), new FSlateImageBrush(Logo, FVector2D(20.0, 20.0)));
		FSlateStyleRegistry::RegisterSlateStyle(*ToolbarStyle);

		UToolMenu* Toolbar = UToolMenus::Get()->ExtendMenu(TEXT("LevelEditor.LevelEditorToolBar.User"));
		FToolMenuSection& Section = Toolbar->FindOrAddSection(TEXT("ModFramework"), FText::GetEmpty(),
		                                                      FToolMenuInsert(NAME_None, EToolMenuInsertType::First));
		FToolMenuEntry Entry = FToolMenuEntry::InitComboButton(
		    TEXT("ModFramework"), FUIAction(),
		    FNewToolMenuDelegate::CreateRaw(this, &FModFrameworkEditorModule::BuildModMenu), LOCTEXT("Mod", "Mod"),
		    LOCTEXT("ToolbarTip", "Mod 工具和项目设置"), FSlateIcon(ToolbarStyle->GetStyleSetName(), TEXT("Mod.Logo")));
		Entry.StyleNameOverride = TEXT("AssetEditorToolbar");
		Section.AddEntry(Entry);
	}

	void BuildModMenu(UToolMenu* Menu)
	{
		FToolMenuSection& Section = Menu->AddSection(TEXT("ModFramework"));
		Section.AddMenuEntry(TEXT("GenerateModDevelopmentPlugin"), LOCTEXT("Generate", "生成 Mod SDK"),
		                     LOCTEXT("GenerateTip", "从当前游戏工程生成可直接复制给 Mod 作者的 SDK。"),
		                     FSlateIcon(FAppStyle::GetAppStyleSetName(), TEXT("Icons.Package")),
		                     FUIAction(FExecuteAction::CreateRaw(this, &FModFrameworkEditorModule::StartBuild),
		                               FCanExecuteAction::CreateRaw(this, &FModFrameworkEditorModule::CanStartBuild)));
		Section.AddMenuEntry(TEXT("ModProjectSettings"), LOCTEXT("Settings", "Mod 相关设置"),
		                     LOCTEXT("SettingsTip", "打开项目设置中的插件 → Mod Framework。"),
		                     FSlateIcon(FAppStyle::GetAppStyleSetName(), TEXT("Icons.Settings")),
		                     FExecuteAction::CreateLambda(
		                         []
		                         {
			                         FModuleManager::LoadModuleChecked<ISettingsModule>(TEXT("Settings"))
			                             .ShowViewer(TEXT("Project"), TEXT("Plugins"), TEXT("ModFramework"));
		                         }));
		Section.AddMenuEntry(TEXT("ModFeedback"), LOCTEXT("Feedback", "问题反馈"),
		                     LOCTEXT("FeedbackTip", "在浏览器中打开 UnrealModFramework 的 GitHub Issues 页面。"),
		                     FSlateIcon(FAppStyle::GetAppStyleSetName(), TEXT("Icons.OpenInBrowser")),
		                     FExecuteAction::CreateLambda(
		                         [] {
			                         FPlatformProcess::LaunchURL(
			                             TEXT("https://github.com/Nelaric/UnrealModFramework/issues"), nullptr,
			                             nullptr);
		                         }));
	}

	bool CanStartBuild() const
	{
		return TaskFile.IsEmpty() && !AuthorProcess && GEditor && !GEditor->PlayWorld;
	}

	void StartBuild()
	{
		// PIE or another build can start while the menu is open.
		if (!CanStartBuild())
		{
			return;
		}
		const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("ModFramework"));
		if (!Plugin)
		{
			ReportError(LOCTEXT("MissingPlugin", "找不到 ModFramework 插件目录。"));
			return;
		}
		const FString Project = Absolute(FPaths::GetProjectFilePath());
		const FString Engine = Absolute(FPaths::EngineDir());
		FDevelopmentPluginBuild Build;
		FText Error;
		if (!FDevelopmentPluginBuild::TryPrepare(Plugin->GetBaseDir(), Engine, Project, Build, Error))
		{
			ReportError(Error);
			return;
		}
		if (!UEditorLoadingAndSavingUtils::SaveDirtyPackages(true, true))
		{
			ReportError(LOCTEXT("AuthorSaveFailed", "无法保存游戏工程资产，生成 Mod SDK 已停止。"));
			return;
		}
		AuthorResultFile = FPaths::GetPath(Project) / TEXT("Intermediate/ModTools/DevelopmentSDK/AuthorResult.json");
		AuthorFinished.Store(false);
		AuthorProcess =
		    MakeUnique<FMonitoredProcess>(Build.Executable, Build.Arguments, FPaths::GetPath(Project), true);
		AuthorProcess->OnOutput().BindLambda([](const FString& Line)
		                                     { UE_LOG(LogModFrameworkEditor, Display, TEXT("%s"), *Line); });
		AuthorProcess->OnCompleted().BindLambda(
		    [this](int32 Code)
		    {
			    AuthorExitCode.Store(Code);
			    AuthorFinished.Store(true);
		    });
		if (!AuthorProcess->Launch())
		{
			AuthorProcess.Reset();
			ReportError(LOCTEXT("AuthorLaunchFailed", "无法启动 ModTool。"));
			return;
		}
		FNotificationInfo Info(LOCTEXT("AuthorStarted", "正在生成 Mod SDK"));
		Info.bFireAndForget = false;
		Info.bUseThrobber = true;
		if (const auto Item = FSlateNotificationManager::Get().AddNotification(Info))
		{
			Item->SetCompletionState(SNotificationItem::CS_Pending);
			AuthorNotification = Item;
		}
		AuthorTickHandle = FTSTicker::GetCoreTicker().AddTicker(
		    FTickerDelegate::CreateRaw(this, &FModFrameworkEditorModule::TickAuthorBuild), 0.25f);
	}

	bool TickAuthorBuild(float)
	{
		if (!AuthorFinished.Load())
		{
			return true;
		}
		AuthorProcess.Reset();
		AuthorTickHandle.Reset();
		if (const auto Item = AuthorNotification.Pin())
		{
			Item->ExpireAndFadeout();
		}
		AuthorNotification.Reset();
		FString Text, Bundle;
		TSharedPtr<FJsonObject> Result;
		if (AuthorExitCode.Load() == 0 && FFileHelper::LoadFileToString(Text, *AuthorResultFile) &&
		    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Result) && Result &&
		    Result->TryGetStringField(TEXT("authorPlugin"), Bundle) &&
		    FPaths::FileExists(Bundle / TEXT("Manifest.json")))
		{
			Notify(LOCTEXT("AuthorSucceeded", "Mod SDK 已生成，可以复制到 Mod 工程的 Plugins 目录。"),
			       SNotificationItem::CS_Success, AuthorResultFile, Bundle);
		}
		else
		{
			ReportError(LOCTEXT("AuthorFailed", "生成 Mod SDK 失败。请查看输出日志。"), AuthorResultFile);
		}
		return false;
	}

	void BeginMonitoring(const FString& File)
	{
		TaskFile = File;
		LastStage.Reset();
		BuildLogOffset = 0;
		BuildLogTail.Reset();
		bRequestedClose = false;
		TickHandle = FTSTicker::GetCoreTicker().AddTicker(
		    FTickerDelegate::CreateRaw(this, &FModFrameworkEditorModule::TickBuild), 0.25f);
	}

	bool RelayBuildLog(const FString& Path, bool bFinished)
	{
		if (Path.IsEmpty())
		{
			return true;
		}
		TUniquePtr<IFileHandle> File(FPlatformFileManager::Get().GetPlatformFile().OpenRead(*Path, true));
		if (!File)
		{
			return true;
		}
		const int64 Size = File->Size();
		if (Size < 0)
		{
			return true;
		}
		if (Size < BuildLogOffset)
		{
			BuildLogOffset = 0;
			BuildLogTail.Reset();
		}
		const int32 ReadSize = static_cast<int32>(FMath::Min<int64>(Size - BuildLogOffset, 64 * 1024));
		if (ReadSize > 0)
		{
			if (!File->Seek(BuildLogOffset))
			{
				return true;
			}
			const int32 Added = BuildLogTail.AddUninitialized(ReadSize);
			if (!File->Read(BuildLogTail.GetData() + Added, ReadSize))
			{
				BuildLogTail.SetNum(Added, EAllowShrinking::No);
				return true;
			}
			BuildLogOffset += ReadSize;
			int32 LineStart = 0;
			for (int32 Index = Added; Index < BuildLogTail.Num(); ++Index)
			{
				if (BuildLogTail[Index] == '\n')
				{
					WriteBuildLogLine(BuildLogTail.GetData() + LineStart, Index - LineStart);
					LineStart = Index + 1;
				}
			}
			if (LineStart > 0)
			{
				BuildLogTail.RemoveAt(0, LineStart, EAllowShrinking::No);
			}
		}
		const bool bAtEnd = BuildLogOffset == Size;
		if (bFinished && bAtEnd && !BuildLogTail.IsEmpty())
		{
			WriteBuildLogLine(BuildLogTail.GetData(), BuildLogTail.Num());
			BuildLogTail.Reset();
		}
		return bAtEnd;
	}

	void EnsureNotification()
	{
		if (Notification.IsValid() || !FSlateApplication::IsInitialized())
		{
			return;
		}
		FNotificationInfo Info(LOCTEXT("Started", "正在构建 Mod 开发 SDK"));
		Info.bFireAndForget = false;
		Info.bUseThrobber = true;
		Info.HyperlinkText = LOCTEXT("LiveLog", "打开构建日志");
		Info.Hyperlink = FSimpleDelegate::CreateStatic(&OpenBuildLog);
		Info.ButtonDetails.Emplace(LOCTEXT("Cancel", "取消"), FText::GetEmpty(),
		                           FSimpleDelegate::CreateRaw(this, &FModFrameworkEditorModule::CancelBuild));
		if (const auto Item = FSlateNotificationManager::Get().AddNotification(Info))
		{
			Item->SetCompletionState(SNotificationItem::CS_Pending);
			Notification = Item;
		}
	}

	bool Respond(const TCHAR* Name, const TSharedRef<FJsonObject>& Response)
	{
		const FString Path = FPaths::GetPath(TaskFile) / Name;
		if (PublishResponse(Path, Response))
		{
			return true;
		}
		ReportError(FText::Format(LOCTEXT("ResponseFailed", "无法更新构建任务 {0}。"), FText::FromString(Path)));
		return false;
	}

	void Fail(const FString& Error)
	{
		const auto Response = MakeShared<FJsonObject>();
		Response->SetStringField(TEXT("error"), Error);
		Respond(TEXT("Error.json"), Response);
	}

	void CancelBuild()
	{
		// The coordinator owns cancellation and rollback of its build. The
		// Editor requests it through a marker in this task directory.
		const FString Path = FPaths::GetPath(TaskFile) / TEXT("Cancel");
		FFileHelper::SaveStringToFile(TEXT("Cancelled"), *Path);
	}

	bool ValidateModules(const FJsonObject& Task, FString& Error) const
	{
		FString RunningEngine = Absolute(FPaths::EngineDir());
		const FString RequestedEngineDirectory = Task.GetStringField(TEXT("engine"));
		FString ExpectedEngine = Absolute(RequestedEngineDirectory);
		FPaths::NormalizeDirectoryName(RunningEngine);
		FPaths::NormalizeDirectoryName(ExpectedEngine);

		const FString ExpectedTarget = Task.GetStringField(TEXT("target"));
		const FString ExpectedPlatform = Task.GetStringField(TEXT("platform"));
		const FString ExpectedConfiguration = Task.GetStringField(TEXT("configuration"));
		if (ExpectedTarget != FPlatformMisc::GetUBTTargetName() ||
		    ExpectedPlatform != FPlatformMisc::GetUBTPlatform() ||
		    ExpectedConfiguration != FModuleManager::GetUBTConfiguration() ||
		    !FPaths::IsSamePath(RunningEngine, ExpectedEngine))
		{
			Error = FString::Printf(TEXT("Editor identity differs. Expected %s %s %s at %s, running %s %s %s at %s."),
			                        *ExpectedTarget, *ExpectedPlatform, *ExpectedConfiguration, *ExpectedEngine,
			                        FPlatformMisc::GetUBTTargetName(), FPlatformMisc::GetUBTPlatform(),
			                        FModuleManager::GetUBTConfiguration(), *RunningEngine);
			return false;
		}

		const TSharedPtr<FJsonObject>* Modules = nullptr;
		if (!Task.TryGetObjectField(TEXT("modules"), Modules) || !Modules || !Modules->IsValid())
		{
			Error = TEXT("The verified UBT module manifest is missing.");
			return false;
		}
		return CheckLoadedEditorModules(**Modules, Absolute(FPaths::EngineDir()), bReloaded, Error);
	}

	bool HasCoordinatorExited(const FJsonObject& Task)
	{
		if (Process.IsValid())
		{
			return !FPlatformProcess::IsProcRunning(Process);
		}
		int32 CoordinatorPid = 0;
		return Task.TryGetNumberField(TEXT("coordinatorPid"), CoordinatorPid) && CoordinatorPid > 0 &&
		       !FPlatformProcess::IsApplicationRunning(CoordinatorPid);
	}

	bool TickBuild(float)
	{
		const auto Task = ReadTask(TaskFile);
		if (!Task)
		{
			return true;
		}
		FString Stage = Task->GetStringField(TEXT("stage"));
		const FString Log = Task->GetStringField(TEXT("log"));
		bool bFinished = Stage == TEXT("Completed") || Stage == TEXT("Failed") || Stage == TEXT("Cancelled");
		if (!bFinished && HasCoordinatorExited(*Task))
		{
			Stage = TEXT("Failed");
			bFinished = true;
			Task->SetStringField(TEXT("stage"), Stage);
			Task->SetStringField(TEXT("error"), TEXT("The build coordinator exited before publishing a result."));
			PublishResponse(TaskFile, Task.ToSharedRef(), true);
		}
		const bool bLogDrained = RelayBuildLog(Log, bFinished);
		if (bFinished)
		{
			return bLogDrained ? Finish(*Task, Stage, Log) : true;
		}
		EnsureNotification();
		// INVARIANT: Only the current stage's assigned Editor may respond.
		// A different Editor can still relay the coordinator's log.
		if (LastStage == Stage || Task->GetIntegerField(TEXT("editorPid")) != FPlatformProcess::GetCurrentProcessId())
		{
			return true;
		}
		if (Stage == TEXT("CheckingLoadedModules") || Stage == TEXT("WaitingForEditorReady"))
		{
			if (!GEditor ||
			    FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get().IsLoadingAssets())
			{
				return true;
			}
			FString Reason;
			const auto Response = MakeShared<FJsonObject>();
			Response->SetBoolField(TEXT("matches"), ValidateModules(*Task, Reason));
			Response->SetStringField(TEXT("reason"), Reason);
			const FString Name = FString::Printf(TEXT("Loaded-%u.json"), FPlatformProcess::GetCurrentProcessId());
			Respond(*Name, Response);
		}
		else if (Stage == TEXT("AwaitingConfirmation"))
		{
			LastStage = Stage;
			const bool bRestartOnly = Task->GetStringField(TEXT("hostState")) == TEXT("NeedsRestart");
			const FText Action = bRestartOnly ? LOCTEXT("Restart", "需要重新启动当前宿主 Editor。")
			                                  : LOCTEXT("Update", "需要关闭当前宿主 Editor 并原地增量更新一次。");
			const FText Question = FText::Format(LOCTEXT("Confirm", "{0}\n{1}\n\n保存资产并继续构建 Mod 开发 SDK？"),
			                                     Action, FText::FromString(Task->GetStringField(TEXT("reason"))));
			const bool bConsent = FMessageDialog::Open(EAppMsgType::YesNo, Question) == EAppReturnType::Yes;
			if (bConsent && !SavePackages())
			{
				Fail(TEXT("Saving the project assets did not complete. The Editor was left open."));
				LastStage = Stage;
				return true;
			}
			const auto Response = MakeShared<FJsonObject>();
			Response->SetBoolField(TEXT("accepted"), bConsent);
			Respond(TEXT("Consent.json"), Response);
		}
		else if (Stage == TEXT("WaitingForEditorExit"))
		{
			LastStage = Stage;
			IMainFrameModule::Get().RequestCloseEditor();
			bRequestedClose = GEngine->DeferredCommands.Contains(TEXT("QUIT_EDITOR"));
			if (!bRequestedClose)
			{
				CancelBuild();
			}
		}
		else if (Stage == TEXT("PreparingMetadata"))
		{
			LastStage = Stage;
			if (SavePackages())
			{
				Respond(TEXT("AssetsSaved.json"), MakeShared<FJsonObject>());
			}
			else
			{
				Fail(TEXT("Saving the project assets did not complete. Metadata export was stopped."));
			}
		}
		else if (Stage == TEXT("ExtractingMetadata"))
		{
			LastStage = Stage;
			Extract(*Task);
		}
		if (const auto Item = Notification.Pin())
		{
			Item->SetSubText(FText::FromString(Stage));
		}
		LastStage = Stage;
		return true;
	}

	void Extract(const FJsonObject& Task)
	{
		const FString Directory = FPaths::GetPath(TaskFile);
		FString Error;
		// COMPAT: Asset loading during export may load additional modules.
		// Verify the Editor identity again before publishing readiness.
		if (!ValidateModules(Task, Error) ||
		    !ExportCodeGenerator::FMetadataOptionsExporter::Export(Directory / TEXT("MetadataOptions.json"), Error) ||
		    !ExportCodeGenerator::FBlueprintMetadataExporter::Export(Directory / TEXT("BlueprintExports.json"),
		                                                             Error) ||
		    !ValidateModules(Task, Error))
		{
			Fail(Error);
			return;
		}
		Respond(TEXT("ExportsReady.json"), MakeShared<FJsonObject>());
	}

	bool Finish(const FJsonObject& Task, const FString& Stage, const FString& Log)
	{
		if (const auto Item = Notification.Pin())
		{
			Item->ExpireAndFadeout();
		}
		Notification.Reset();
		ReleaseProcess();
		TaskFile.Reset();
		TickHandle.Reset();
		const TSharedPtr<FJsonObject>* Result = nullptr;
		FString Bundle;
		if (Stage == TEXT("Completed") && Task.TryGetObjectField(TEXT("result"), Result) && Result &&
		    (*Result)->TryGetStringField(TEXT("bundle"), Bundle) && FPaths::FileExists(Bundle / TEXT("Manifest.json")))
		{
			Notify(LOCTEXT("Succeeded", "Mod 开发 SDK 已构建并验证。"), SNotificationItem::CS_Success, Log, Bundle);
		}
		else if (Stage == TEXT("Cancelled"))
		{
			Notify(LOCTEXT("Cancelled", "已取消 Mod 开发 SDK 构建。"), SNotificationItem::CS_None, Log);
		}
		else
		{
			FString Error;
			Task.TryGetStringField(TEXT("error"), Error);
			ReportError(FText::Format(LOCTEXT("Failed", "Mod 开发 SDK 构建失败。\n{0}"), FText::FromString(Error)),
			            Log);
		}
		return false;
	}

	void ReleaseProcess()
	{
		if (Process.IsValid())
		{
			FPlatformProcess::CloseProc(Process);
			Process.Reset();
		}
	}

	TStrongObjectPtr<UModProjectSettings> SettingsObject;
	TUniquePtr<FSlateStyleSet> ToolbarStyle;
	FProcHandle Process;
	TUniquePtr<FMonitoredProcess> AuthorProcess;
	FTSTicker::FDelegateHandle AuthorTickHandle;
	TWeakPtr<SNotificationItem> AuthorNotification;
	FString AuthorResultFile;
	TAtomic<bool> AuthorFinished{false};
	TAtomic<int32> AuthorExitCode{1};
	FTSTicker::FDelegateHandle TickHandle;
	FDelegateHandle ReloadHandle;
	TWeakPtr<SNotificationItem> Notification;
	FString TaskFile;
	FString LastStage;
	TArray<uint8> BuildLogTail;
	int64 BuildLogOffset = 0;
	bool bReloaded = false;
	bool bRequestedClose = false;
};
} // namespace Mod::FrameworkEditor

IMPLEMENT_MODULE(Mod::FrameworkEditor::FModFrameworkEditorModule, ModFrameworkEditor);

#undef LOCTEXT_NAMESPACE
