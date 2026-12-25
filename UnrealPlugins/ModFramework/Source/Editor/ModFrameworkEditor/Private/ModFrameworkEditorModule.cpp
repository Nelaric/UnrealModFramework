// Copyright (c) 2026 Nelaric Contributors
#include "DevelopmentPluginBuild.h"
#include "LoadedEditorModules.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "BlueprintMetadataExporter.h"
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
#include "ISettingsContainer.h"
#include "ISettingsModule.h"
#include "MetadataOptionsExporter.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/MessageDialog.h"
#include "Misc/MonitoredProcess.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "ModProjectSettings.h"
#include "ModToolbarMenu.h"
#include "Modules/ModuleManager.h"
#include "OutputLogModule.h"
#include "Serialization/JsonSerializer.h"
#include "Styling/AppStyle.h"
#include "ToolMenus.h"
#include "UObject/UObjectGlobals.h"
#include "Widgets/Notifications/SNotificationList.h"

#define LOCTEXT_NAMESPACE "ModFrameworkEditor"

DEFINE_LOG_CATEGORY_STATIC(LogModFrameworkEditor, Log, All);

namespace Mod::FrameworkEditor
{
namespace
{
FText BuildStageLabel(const FString& Stage)
{
	static const TMap<FString, FText> Labels{
	    {TEXT("Pending"), LOCTEXT("StagePending", "Waiting to start")},
	    {TEXT("CheckingHost"), LOCTEXT("StageCheckingHost", "Checking the host project")},
	    {TEXT("CheckingLoadedModules"), LOCTEXT("StageCheckingLoadedModules", "Checking loaded modules")},
	    {TEXT("AwaitingConfirmation"), LOCTEXT("StageAwaitingConfirmation", "Waiting for confirmation")},
	    {TEXT("WaitingForEditorExit"), LOCTEXT("StageWaitingForEditorExit", "Waiting for the editor to close")},
	    {TEXT("UpdatingHost"), LOCTEXT("StageUpdatingHost", "Updating the host project")},
	    {TEXT("RestartingEditor"), LOCTEXT("StageRestartingEditor", "Restarting the editor")},
	    {TEXT("WaitingForEditorReady"), LOCTEXT("StageWaitingForEditorReady", "Waiting for the editor to start")},
	    {TEXT("PreparingMetadata"), LOCTEXT("StagePreparingMetadata", "Preparing metadata")},
	    {TEXT("ExtractingMetadata"), LOCTEXT("StageExtractingMetadata", "Extracting metadata")},
	    {TEXT("GeneratingContract"), LOCTEXT("StageGeneratingContract", "Generating the SDK contract")},
	    {TEXT("BuildingSDK"), LOCTEXT("StageBuildingSDK", "Building the SDK")},
	};
	const FText* Label = Labels.Find(Stage);
	return Label ? *Label : FText::AsCultureInvariant(Stage);
}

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
		Info.HyperlinkText = LOCTEXT("OpenLog", "Open Build Log");
		Info.Hyperlink = FSimpleDelegate::CreateStatic(&OpenBuildLog);
	}
	if (!Bundle.IsEmpty())
	{
		Info.ButtonDetails.Emplace(
		    LOCTEXT("OpenSDK", "Open Output Folder"), FText::GetEmpty(),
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
		ProjectPages.Reset();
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
		auto& Settings = FModuleManager::LoadModuleChecked<ISettingsModule>(TEXT("Settings"));
		Settings.GetContainer(TEXT("Project"))
		    ->DescribeCategory(TEXT("ModFramework"), LOCTEXT("Framework", "Mod Framework"),
		                       LOCTEXT("FrameworkDescription", "Configure Mod development, loading and extensions. "
		                                                       "Settings are saved in Config/DefaultGameMod.ini."));

		// UE sorts sections by localized title. Number the regular pages and leave the experimental page last.
		ProjectPages.Add(
		    *NewObject<UModSDKProjectSettings>(), LOCTEXT("SDK", "1. SDK Generation"),
		    LOCTEXT("SDKDescription", "Configure the identity and target platforms of the SDK for Mod authors."));
		ProjectPages.Add(
		    *NewObject<UModExportProjectSettings>(), LOCTEXT("Exports", "2. API and Event Exports"),
		    LOCTEXT("ExportsDescription",
		            "Set available scopes, threads, permissions and publishing rules for APIs and events."));
		ProjectPages.Add(
		    *NewObject<UModLoaderProjectSettings>(), LOCTEXT("Loading", "3. Startup and Loading"),
		    LOCTEXT("LoadingDescription", "Configure how the game discovers, enables and loads Mods at startup."));
		ProjectPages.Add(*NewObject<UModExperimentalProjectSettings>(), LOCTEXT("Experimental", "Experimental"),
		                 LOCTEXT("ExperimentalDescription",
		                         "Experimental features may change. Compatibility and stability are not guaranteed."));
	}

	void RegisterMenus()
	{
		FToolMenuOwnerScoped Owner(this);
		const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("ModFramework"));
		if (!Plugin)
		{
			ReportError(LOCTEXT("MissingPlugin", "Could not find the ModFramework plugin folder."));
			return;
		}

		FToolMenuSection& Section =
		    Mod::Editor::RegisterModToolbarMenu(TEXT("ModFramework"), Plugin->GetBaseDir(), LOCTEXT("Mod", "Mod"),
		                                        LOCTEXT("ToolbarTip", "Mod tools and project settings"));
		Section.AddMenuEntry(
		    TEXT("GenerateModDevelopmentPlugin"), LOCTEXT("Generate", "Generate Mod SDK"),
		    LOCTEXT("GenerateTip", "Generate a Mod SDK for Mod authors from the current game project."),
		    FSlateIcon(FAppStyle::GetAppStyleSetName(), TEXT("Icons.Package")),
		    FUIAction(FExecuteAction::CreateRaw(this, &FModFrameworkEditorModule::StartBuild),
		              FCanExecuteAction::CreateRaw(this, &FModFrameworkEditorModule::CanStartBuild)));
		Section.AddMenuEntry(TEXT("ModProjectSettings"), LOCTEXT("Settings", "Mod Settings"),
		                     LOCTEXT("SettingsTip", "Open Mod Framework → SDK Generation in Project Settings."),
		                     FSlateIcon(FAppStyle::GetAppStyleSetName(), TEXT("Icons.Settings")),
		                     FExecuteAction::CreateLambda(
		                         []
		                         {
			                         FModuleManager::LoadModuleChecked<ISettingsModule>(TEXT("Settings"))
			                             .ShowViewer(TEXT("Project"), TEXT("ModFramework"),
			                                         UModSDKProjectSettings::StaticClass()->GetFName());
		                         }));
		Section.AddMenuEntry(TEXT("ModFeedback"), LOCTEXT("Feedback", "Feedback"),
		                     LOCTEXT("FeedbackTip", "Open UnrealModFramework issues on GitHub in a browser."),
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
			ReportError(LOCTEXT("MissingPlugin", "Could not find the ModFramework plugin folder."));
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
			ReportError(LOCTEXT("AuthorSaveFailed", "Could not save game assets. Mod SDK generation stopped."));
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
			ReportError(LOCTEXT("AuthorLaunchFailed", "Could not start ModTool."));
			return;
		}
		FNotificationInfo Info(LOCTEXT("AuthorStarted", "Generating Mod SDK"));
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
			Notify(LOCTEXT("AuthorSucceeded", "Mod SDK generated. Copy it to the Plugins folder of the Mod project."),
			       SNotificationItem::CS_Success, AuthorResultFile, Bundle);
		}
		else
		{
			ReportError(LOCTEXT("AuthorFailed", "Could not generate the Mod SDK. See the Output Log for details."),
			            AuthorResultFile);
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
		FNotificationInfo Info(LOCTEXT("Started", "Building Mod development SDK"));
		Info.bFireAndForget = false;
		Info.bUseThrobber = true;
		Info.HyperlinkText = LOCTEXT("LiveLog", "Open Build Log");
		Info.Hyperlink = FSimpleDelegate::CreateStatic(&OpenBuildLog);
		Info.ButtonDetails.Emplace(LOCTEXT("Cancel", "Cancel"), FText::GetEmpty(),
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
		ReportError(
		    FText::Format(LOCTEXT("ResponseFailed", "Could not update build task {0}."), FText::FromString(Path)));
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
			const FText Action =
			    bRestartOnly ? LOCTEXT("Restart", "The host editor needs to restart.")
			                 : LOCTEXT("Update", "The host editor must close for an incremental update in place.");
			const FText Question = FText::Format(
			    LOCTEXT("Confirm", "{0}\n{1}\n\nSave assets and continue building the Mod development SDK?"), Action,
			    FText::FromString(Task->GetStringField(TEXT("reason"))));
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
			Item->SetSubText(BuildStageLabel(Stage));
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
			Notify(LOCTEXT("Succeeded", "The Mod development SDK was built and verified."),
			       SNotificationItem::CS_Success, Log, Bundle);
		}
		else if (Stage == TEXT("Cancelled"))
		{
			Notify(LOCTEXT("Cancelled", "Mod development SDK build cancelled."), SNotificationItem::CS_None, Log);
		}
		else
		{
			FString Error;
			Task.TryGetStringField(TEXT("error"), Error);
			ReportError(
			    FText::Format(LOCTEXT("Failed", "Mod development SDK build failed.\n{0}"), FText::FromString(Error)),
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

	Mod::Editor::FProjectSettingsPages ProjectPages;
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
