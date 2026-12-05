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
#include "Framework/Notifications/NotificationManager.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "Interfaces/IMainFrameModule.h"
#include "Interfaces/IPluginManager.h"
#include "MetadataOptionsExporter.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/MessageDialog.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "OutputLogModule.h"
#include "Serialization/JsonSerializer.h"
#include "Styling/AppStyle.h"
#include "ToolMenus.h"
#include "UObject/UObjectGlobals.h"
#include "Widgets/Notifications/SNotificationList.h"

#define LOCTEXT_NAMESPACE "ModRuntimeEditor"

DEFINE_LOG_CATEGORY_STATIC(LogModRuntimeEditor, Log, All);

namespace Mod::RuntimeEditor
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
	if (FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Task) && Task &&
	    Task->GetStringField(TEXT("format")) == TEXT("UMF.EditorSdkTask"))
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
		UE_LOG(LogModRuntimeEditor, Display, TEXT("%.*s"), Line.Length(), Line.Get());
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
	UE_LOG(LogModRuntimeEditor, Error, TEXT("%s"), *Message.ToString());
	Notify(Message, SNotificationItem::CS_Fail, Log);
}
} // namespace

class FModRuntimeEditorModule final : public IModuleInterface
{
public:
	void StartupModule() override
	{
		if (IsRunningCommandlet())
		{
			return;
		}
		ExportCodeGenerator::FMetadataOptionsExporter::ReadRedirectConfigHash(StartupRedirects);
		ReloadHandle = FCoreUObjectDelegates::ReloadCompleteDelegate.AddLambda([this](EReloadCompleteReason)
		                                                                       { bReloaded = true; });
		UToolMenus::RegisterStartupCallback(
		    FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FModRuntimeEditorModule::RegisterMenus));

		FString Resume;
		FGuid Id;
		if (FParse::Value(FCommandLine::Get(), TEXT("UmfResumeDevelopment="), Resume) &&
		    FGuid::ParseExact(Resume, EGuidFormats::Digits, Id))
		{
			const FString Relative = Id.ToString(EGuidFormats::Digits).ToLower() / TEXT("Task.json");
			FString File = TaskDirectory() / Relative;
			auto Task = ReadTask(File);
			for (const TCHAR* LegacyTasks :
			     {TEXT("Intermediate/ModTools/DevelopmentKit/Tasks"), TEXT("Saved/ModTools/DevelopmentKit/Tasks")})
			{
				if (Task)
				{
					break;
				}
				File = Absolute(FPaths::ProjectDir()) / LegacyTasks / Relative;
				Task = ReadTask(File);
			}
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
		FCoreUObjectDelegates::ReloadCompleteDelegate.Remove(ReloadHandle);
		FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
		if (!TaskFile.IsEmpty() && !bRequestedClose)
		{
			CancelBuild();
		}
		ReleaseProcess();
	}

private:
	void RegisterMenus()
	{
		FToolMenuOwnerScoped Owner(this);
		UToolMenu* Menu = UToolMenus::Get()->ExtendMenu(TEXT("LevelEditor.MainMenu.Tools"));
		FToolMenuSection& Section = Menu->FindOrAddSection(TEXT("ModRuntime"), LOCTEXT("Section", "Mod Runtime"));
		Section.AddMenuEntry(
		    TEXT("GenerateModDevelopmentPlugin"), LOCTEXT("Generate", "构建 Mod 开发 SDK"),
		    LOCTEXT("GenerateTip", "从当前宿主 Editor 提取契约并构建 Mod 开发 SDK。"),
		    FSlateIcon(FAppStyle::GetAppStyleSetName(), TEXT("Icons.Build")),
		    FToolUIAction(FToolMenuExecuteAction::CreateRaw(this, &FModRuntimeEditorModule::StartBuild),
		                  FToolMenuCanExecuteAction::CreateLambda(
		                      [this](const FToolMenuContext&)
		                      { return TaskFile.IsEmpty() && GEditor && !GEditor->PlayWorld; }),
		                  FToolMenuGetActionCheckState()));
	}

	void StartBuild(const FToolMenuContext&)
	{
		if (!TaskFile.IsEmpty() || !GEditor || GEditor->PlayWorld)
		{
			return;
		}
		const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("ModRuntime"));
		if (!Plugin)
		{
			ReportError(LOCTEXT("MissingPlugin", "找不到 ModRuntime 插件目录。"));
			return;
		}
		const FString Project = Absolute(FPaths::GetProjectFilePath());
		const FString Engine = Absolute(FPaths::EngineDir());
		const FString Id = FGuid::NewGuid().ToString(EGuidFormats::Digits).ToLower();
		const FString Directory = TaskDirectory() / Id;
		const FString File = Directory / TEXT("Task.json");
		FDevelopmentPluginBuild Build;
		FText Error;
		if (!FDevelopmentPluginBuild::TryPrepare(Plugin->GetBaseDir(), Engine, Project, File, Build, Error))
		{
			ReportError(Error);
			return;
		}

		const auto Task = MakeShared<FJsonObject>();
		Task->SetStringField(TEXT("format"), TEXT("UMF.EditorSdkTask"));
		Task->SetNumberField(TEXT("schemaVersion"), 1);
		Task->SetStringField(TEXT("taskId"), Id);
		Task->SetStringField(TEXT("project"), Project);
		Task->SetStringField(TEXT("engine"), Engine);
		Task->SetStringField(TEXT("target"), FPlatformMisc::GetUBTTargetName());
		Task->SetStringField(TEXT("platform"), FPlatformMisc::GetUBTPlatform());
		Task->SetStringField(TEXT("configuration"), FModuleManager::GetUBTConfiguration());
#if PLATFORM_CPU_ARM_FAMILY
		Task->SetStringField(TEXT("architecture"), TEXT("arm64"));
#else
		Task->SetStringField(TEXT("architecture"), TEXT("x64"));
#endif
		Task->SetStringField(TEXT("outputDirectory"), Build.OutputDirectory);
		Task->SetStringField(TEXT("sdkTool"), Build.SDKTool);
		Task->SetNumberField(TEXT("editorPid"), FPlatformProcess::GetCurrentProcessId());
		Task->SetStringField(TEXT("editorExecutable"), Absolute(FPlatformProcess::ExecutablePath()));
		TArray<TSharedPtr<FJsonValue>> Flags;
		for (const TCHAR* Flag : {TEXT("NullRHI"), TEXT("Unattended"), TEXT("NoP4"), TEXT("NoSound")})
		{
			if (FParse::Param(FCommandLine::Get(), Flag))
			{
				Flags.Add(MakeShared<FJsonValueString>(FString(TEXT("-")) + Flag));
			}
		}
		Task->SetArrayField(TEXT("editorFlags"), MoveTemp(Flags));
		Task->SetStringField(TEXT("stage"), TEXT("Pending"));
		Task->SetNumberField(TEXT("hostUpdates"), 0);
		Task->SetNumberField(TEXT("editorRestarts"), 0);
		Task->SetStringField(TEXT("log"), Directory / TEXT("Build.log"));
		const auto Modules = MakeShared<FJsonObject>();
		TArray<FModuleStatus> Loaded;
		FModuleManager::Get().QueryModules(Loaded);
		for (const auto& Module : Loaded)
		{
			if (Module.bIsLoaded && !FPaths::IsUnderDirectory(Module.FilePath, Engine))
			{
				Modules->SetStringField(Module.Name, Absolute(Module.FilePath));
			}
		}
		Task->SetObjectField(TEXT("modules"), Modules);
		if (!IFileManager::Get().MakeDirectory(*Directory, true) || !PublishResponse(File, Task))
		{
			ReportError(LOCTEXT("TaskFailed", "无法写入 Mod 开发 SDK 构建任务。"));
			return;
		}
		Process = FPlatformProcess::CreateProc(*Build.Executable, *Build.Arguments, true, true, true, nullptr, 0,
		                                       *FPaths::GetPath(Project), nullptr);
		if (!Process.IsValid())
		{
			const FText Message = LOCTEXT("LaunchFailed", "无法启动 ModBuildTool 的 Editor 构建协调进程。");
			Task->SetStringField(TEXT("stage"), TEXT("Failed"));
			Task->SetStringField(TEXT("error"), Message.ToString());
			PublishResponse(File, Task, true);
			ReportError(Message);
			return;
		}
		BeginMonitoring(File);
	}

	void BeginMonitoring(const FString& File)
	{
		TaskFile = File;
		LastStage.Reset();
		BuildLogOffset = 0;
		BuildLogTail.Reset();
		bRequestedClose = false;
		TickHandle = FTSTicker::GetCoreTicker().AddTicker(
		    FTickerDelegate::CreateRaw(this, &FModRuntimeEditorModule::TickBuild), 0.25f);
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
		                           FSimpleDelegate::CreateRaw(this, &FModRuntimeEditorModule::CancelBuild));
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
		const FString Path = FPaths::GetPath(TaskFile) / TEXT("Cancel");
		FFileHelper::SaveStringToFile(TEXT("Cancelled"), *Path);
	}

	bool ValidateModules(const FJsonObject& Task, FString& Error) const
	{
		FString Engine = Absolute(FPaths::EngineDir());
		FString ExpectedEngine = Absolute(Task.GetStringField(TEXT("engine")));
		FPaths::NormalizeDirectoryName(Engine);
		FPaths::NormalizeDirectoryName(ExpectedEngine);
		const FString Target = Task.GetStringField(TEXT("target"));
		const FString Platform = Task.GetStringField(TEXT("platform"));
		const FString Configuration = Task.GetStringField(TEXT("configuration"));
		if (Target != FPlatformMisc::GetUBTTargetName() || Platform != FPlatformMisc::GetUBTPlatform() ||
		    Configuration != FModuleManager::GetUBTConfiguration() || !FPaths::IsSamePath(Engine, ExpectedEngine))
		{
			Error =
			    FString::Printf(TEXT("Editor identity differs. Expected %s %s %s at %s, running %s %s %s at %s."),
			                    *Target, *Platform, *Configuration, *ExpectedEngine, FPlatformMisc::GetUBTTargetName(),
			                    FPlatformMisc::GetUBTPlatform(), FModuleManager::GetUBTConfiguration(), *Engine);
			return false;
		}

		FString Redirects;
		if (StartupRedirects.IsEmpty() ||
		    !ExportCodeGenerator::FMetadataOptionsExporter::ReadRedirectConfigHash(Redirects) ||
		    Redirects != StartupRedirects)
		{
			Error = TEXT("The CoreRedirect inputs could not be matched to the running Editor session.");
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
		int32 Coordinator = 0;
		if (!bFinished && ((Process.IsValid() && !FPlatformProcess::IsProcRunning(Process)) ||
		                   (!Process.IsValid() && Task->TryGetNumberField(TEXT("coordinatorPid"), Coordinator) &&
		                    Coordinator > 0 && !FPlatformProcess::IsApplicationRunning(Coordinator))))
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
			const FText Action = Task->GetStringField(TEXT("hostState")) == TEXT("NeedsRestart")
			                         ? LOCTEXT("Restart", "需要重新启动当前宿主 Editor。")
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
		if (!ValidateModules(Task, Error) ||
		    !ExportCodeGenerator::FMetadataOptionsExporter::Export(Directory / TEXT("MetadataOptions.json"), Error) ||
		    !ExportCodeGenerator::FBlueprintMetadataExporter::Export(Directory / TEXT("BlueprintExports.json"),
		                                                             Directory / TEXT("ExportScope.json"), Error) ||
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

	FProcHandle Process;
	FTSTicker::FDelegateHandle TickHandle;
	FDelegateHandle ReloadHandle;
	TWeakPtr<SNotificationItem> Notification;
	FString TaskFile;
	FString LastStage;
	FString StartupRedirects;
	TArray<uint8> BuildLogTail;
	int64 BuildLogOffset = 0;
	bool bReloaded = false;
	bool bRequestedClose = false;
};
} // namespace Mod::RuntimeEditor

IMPLEMENT_MODULE(Mod::RuntimeEditor::FModRuntimeEditorModule, ModRuntimeEditor);

#undef LOCTEXT_NAMESPACE
