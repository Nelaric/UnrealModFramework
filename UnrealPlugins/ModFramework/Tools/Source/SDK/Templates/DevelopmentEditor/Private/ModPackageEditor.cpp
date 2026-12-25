// Copyright (c) 2026 Nelaric Contributors
/** @file ModPackageEditor.cpp
 * @brief Start a project packaging job from the author toolbar.
 */
#include "ModPackageEditor.h"

#include "AssetRegistry/AssetData.h"
#include "ContentBrowserMenuContexts.h"
#include "Dialog/SCustomDialog.h"
#include "Dom/JsonObject.h"
#include "Engine/Blueprint.h"
#include "FileHelpers.h"
#include "Framework/Commands/UIAction.h"
#include "Framework/Notifications/NotificationManager.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "ModToolbarMenu.h"
#include "Packaging/ModAuthoring.h"
#include "Packaging/ModPackageBuilder.h"
#include "Packaging/ModProjectCook.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Serialization/JsonSerializer.h"
#include "Styling/AppStyle.h"
#include "Templates/UnrealTemplate.h"
#include "ToolMenus.h"
#include "UObject/Package.h"
#include "UnrealEdMisc.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "ModPackageEditor"

DEFINE_LOG_CATEGORY_STATIC(LogModPackageEditor, Log, All);

namespace Mod::Editor
{
namespace
{
void AddAssetReferenceActions(UToolMenu* Menu, const FString& SDK)
{
	const auto* Context = Menu->FindContext<UContentBrowserAssetContextMenuContext>();
	if (!Context || Context->SelectedAssets.Num() != 1)
	{
		return;
	}
	const FAssetData& Asset = Context->SelectedAssets[0];
	FAssetReference Ref;
	Ref.Source = FAssetReference::SourcePath(Asset.GetObjectPathString(), false);
	const UClass* Type = Asset.GetClass();
	if (Ref.Source.IsEmpty() || !Type || Asset.IsRedirector())
	{
		return;
	}
	Ref.bClass = Type->IsChildOf(UBlueprint::StaticClass());
	if (Ref.bClass)
	{
		Type = UBlueprint::GetBlueprintParentClassFromAssetTags(Asset);
		if (!Type)
		{
			return;
		}
	}
	Ref.Type = Type->GetName();
	FModAuthoring::Preview(
	    SDK,
	    [&](const FString& Executor, IModAuthoring& Tool)
	    {
		    const FText Language = FText::FromString(Executor == TEXT("Wasm") ? TEXT("C++") : Executor);
		    for (bool bSoft : {false, true})
		    {
			    Ref.bSoft = bSoft;
			    const FString Code = Tool.AssetExpression(Ref, Type->GetPrefixCPP());
			    if (Code.IsEmpty())
			    {
				    continue;
			    }
			    const FName Id(*(TEXT("ModAsset.") + Executor + (bSoft ? TEXT(".Soft") : TEXT(".Hard"))));
			    const FText Title = FText::Format(bSoft ? LOCTEXT("CopySoftAsset", "Copy {0} Soft Reference")
			                                            : LOCTEXT("CopyHardAsset", "Copy {0} Hard Reference"),
			                                      Language);
			    Menu->FindOrAddSection(TEXT("ModAssetReferences"))
			        .AddMenuEntry(Id, Title, FText::FromString(Code), FSlateIcon(),
			                      FUIAction(FExecuteAction::CreateLambda(
			                          [Code] { FPlatformApplicationMisc::ClipboardCopy(*Code); })));
		    }
		    return true;
	    });
}

void ReportFailure(const FText& Message)
{
	UE_LOG(LogModPackageEditor, Error, TEXT("%s"), *Message.ToString());
	FNotificationInfo Info(Message);
	Info.bUseSuccessFailIcons = true;
	Info.ExpireDuration = 15.0f;
	if (const auto Item = FSlateNotificationManager::Get().AddNotification(Info))
	{
		Item->SetCompletionState(SNotificationItem::CS_Fail);
	}
}

FText CookTargetLabel(const FModCookTarget& Target)
{
	const FStringView Platform(Target.Platform);
	if (Platform == TEXT("Win64"))
	{
		return LOCTEXT("WindowsPC", "Windows PC (x86_64)");
	}
	if (Platform == TEXT("Linux"))
	{
		return LOCTEXT("LinuxPC", "Linux PC (x86_64)");
	}
	if (Platform == TEXT("IOS"))
	{
		return LOCTEXT("IOSDevice", "iOS / iPadOS (ARM64)");
	}
	if (Platform == TEXT("Mac"))
	{
		return FStringView(Target.Architecture) == TEXT("arm64") ? LOCTEXT("MacApple", "macOS Apple Silicon (ARM64)")
		                                                         : LOCTEXT("MacIntel", "macOS Intel (x86_64)");
	}
	return Platform == TEXT("Android") ? LOCTEXT("AndroidDevice", "Android (ARM64)") : FText::FromString(Target.Name());
}

/** @brief Select a target when the author uses fixed platform cooking.
 * @param OutRequest Receives the version and output path for this job.
 * @return False on cancellation or invalid inputs.
 */
bool ChoosePackageRequest(FModPackageRequest& OutRequest)
{
	bool bRequired;
	FText InputError;
	if (!FModPackageRequest::GetCookTargetRequirement(bRequired, InputError))
	{
		ReportFailure(InputError);
		return false;
	}
	if (!bRequired)
	{
		FText Error;
		if (!FModPackageRequest::ForProject(nullptr, OutRequest, Error))
		{
			ReportFailure(Error);
			return false;
		}
		return true;
	}

	struct FOption
	{
		const FModCookTarget* Target = nullptr;
		FText Label;
		FModPackageRequest Request;
		FText Error;
	};
	using FChoice = TSharedPtr<FOption>;
	TArray<FChoice> Options;
	FChoice Initial;
	const auto* Native = PackageWire::FindHostTarget();
	for (const FModCookTarget& Target : PackageWire::SupportedCookTargets)
	{
		if (!IsModCookTargetAvailable(Target))
		{
			continue;
		}
		const FChoice Option = MakeShared<FOption>();
		Option->Target = &Target;
		Option->Label = CookTargetLabel(Target);
		Options.Add(Option);
		if (&Target == Native)
		{
			Initial = Option;
		}
	}
	if (Options.IsEmpty())
	{
		ReportFailure(
		    LOCTEXT("MissingCookPlatform",
		            "No asset targets are available. Install UE platform support and the corresponding SDK."));
		return false;
	}
	if (!Initial)
	{
		Initial = Options[0];
	}
	const auto Label = SNew(STextBlock);
	const auto Preview = SNew(STextBlock).WrapTextAt(360.0f);
	const auto Select = [Label, Preview](FChoice Choice, ESelectInfo::Type)
	{
		if (!Choice)
		{
			return;
		}
		Label->SetText(Choice->Label);
		Choice->Error = FText::GetEmpty();
		const bool bReady = FModPackageRequest::ForProject(Choice->Target, Choice->Request, Choice->Error);
		Preview->SetText(bReady ? FText::FromString(FPaths::GetCleanFilename(Choice->Request.OutputFile))
		                        : Choice->Error);
	};
	Select(Initial, ESelectInfo::Direct);
	const auto Picker =
	    SNew(SComboBox<FChoice>)
	        .OptionsSource(&Options)
	        .InitiallySelectedItem(Initial)
	        .OnGenerateWidget_Lambda([](FChoice Choice) { return SNew(STextBlock).Text(Choice->Label); })
	        .OnSelectionChanged_Lambda(Select)[Label];
	SCustomDialog::FButton Package(LOCTEXT("BuildForTarget", "Package Mod"));
	Package.SetPrimary(true).SetIsEnabled(TAttribute<bool>::CreateLambda(
	    [Picker]
	    {
		    const auto Choice = Picker->GetSelectedItem();
		    return Choice && Choice->Error.IsEmpty() && !Choice->Request.OutputFile.IsEmpty();
	    }));
	const auto Dialog = SNew(SCustomDialog)
	                        .Title(LOCTEXT("CookTargetTitle", "Select a Target Platform for Mod Assets"))
	                        .ContentAreaPadding(FMargin(12))
	                        .Content()[SNew(SVerticalBox) +
	                                   SVerticalBox::Slot().AutoHeight()[SNew(SBox).WidthOverride(360.0f)[Picker]] +
	                                   SVerticalBox::Slot().AutoHeight().Padding(0, 10, 0, 0)[Preview]]
	                        .Buttons({Package, SCustomDialog::FButton(LOCTEXT("CancelTarget", "Cancel"))});
	if (Dialog->ShowModal() != 0)
	{
		return false;
	}
	const FChoice Selected = Picker->GetSelectedItem();
	if (!Selected || !Selected->Error.IsEmpty())
	{
		return false;
	}
	OutRequest = MoveTemp(Selected->Request);
	return true;
}
} // namespace

FModPackageEditor::~FModPackageEditor()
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
	}
	CloseProcess();
	if (TSharedPtr<SNotificationItem> Item = Notification.Pin())
	{
		Item->SetCompletionState(SNotificationItem::CS_Fail);
		Item->ExpireAndFadeout();
	}
}

void FModPackageEditor::Startup()
{
	if (!IsRunningCommandlet())
	{
		UToolMenus::RegisterStartupCallback(
		    FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FModPackageEditor::RegisterMenus));
	}
}

void FModPackageEditor::RegisterMenus()
{
	FToolMenuOwnerScoped Owner(this);
	const auto Plugin = IPluginManager::Get().GetModuleOwnerPlugin(TEXT("DevelopmentEditor"));
	if (!Plugin)
	{
		ReportFailure(LOCTEXT("MissingSDKPlugin", "Could not find the Mod SDK plugin folder."));
		return;
	}

	UToolMenus::Get()
	    ->ExtendMenu(TEXT("ContentBrowser.AssetContextMenu"))
	    ->AddDynamicSection(TEXT("ModScriptAssets"),
	                        FNewToolMenuDelegate::CreateLambda([SDK = Plugin->GetBaseDir()](UToolMenu* Menu)
	                                                           { AddAssetReferenceActions(Menu, SDK); }));
	const FText Label = LOCTEXT("PackageMod", "Package Mod");
	FToolMenuSection& Section = RegisterModToolbarMenu(TEXT("ModPackaging"), Plugin->GetBaseDir(), Label, Label);
	Section.AddMenuEntry(
	    TEXT("ModPackaging"), Label, LOCTEXT("PackageModTip", "Package the current Mod project as a .mod file."),
	    FSlateIcon(FAppStyle::GetAppStyleSetName(), TEXT("MainFrame.PackageProject")),
	    FUIAction(FExecuteAction::CreateRaw(this, &FModPackageEditor::StartPackaging),
	              FCanExecuteAction::CreateLambda([this] { return !bStarting && !Process.IsValid(); })));
}

void FModPackageEditor::StartPackaging()
{
	if (bStarting || Process.IsValid())
	{
		return;
	}
	const TGuardValue<bool> StartingPackaging(bStarting, true);
	const auto IgnoreNonProjectPackage = [](UPackage* Package)
	{ return !Package->GetName().StartsWith(TEXT("/Game/"), ESearchCase::CaseSensitive); };
	TArray<UPackage*> DirtyPackages;
	FEditorFileUtils::GetDirtyPackages(DirtyPackages, IgnoreNonProjectPackage);
	const bool bSaved = DirtyPackages.IsEmpty() || UEditorLoadingAndSavingUtils::SavePackages(DirtyPackages, true);
	DirtyPackages.Reset();
	FEditorFileUtils::GetDirtyPackages(DirtyPackages, IgnoreNonProjectPackage);
	if (!bSaved || !DirtyPackages.IsEmpty())
	{
		ReportFailure(LOCTEXT("SaveFailed", "Could not save Mod project assets. See the Output Log for details."));
		return;
	}
	FModPackageRequest Request;
	if (!ChoosePackageRequest(Request))
	{
		return;
	}
	WorkDirectory = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("ModPackaging"),
	                                                                  FGuid::NewGuid().ToString(EGuidFormats::Digits)));
	OutputFile = Request.OutputFile;
	const FString RequestFile = FPaths::Combine(WorkDirectory, TEXT("Request.json"));
	FString Json;
	if (!FJsonSerializer::Serialize(Request.ToJson(), TJsonWriterFactory<>::Create(&Json)) ||
	    !IFileManager::Get().MakeDirectory(*WorkDirectory, true) ||
	    !FFileHelper::SaveStringToFile(Json, *RequestFile, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) ||
	    !FPlatformProcess::CreatePipe(ReadPipe, WritePipe))
	{
		CloseProcess();
		ReportFailure(LOCTEXT("PrepareFailed",
		                      "Could not create the packaging task. Check permissions on the project's Saved folder."));
		return;
	}
	const FString LogFile = FPaths::Combine(WorkDirectory, TEXT("Editor.log"));
	FString Arguments =
	    FString::Printf(TEXT("\"%s\" -run=ModPackage -Request=\"%s\" -abslog=\"%s\" ")
	                        TEXT("-unattended -nosplash -NullRHI -UTF8Output -stdout -FullStdOutLogOutput"),
	                    *FPaths::ConvertRelativePathToFull(FPaths::GetProjectFilePath()), *RequestFile, *LogFile);
#if PLATFORM_MAC
	Arguments += FString::Printf(TEXT(" %s"), MacHeadlessEditorArguments);
#endif
	Process = FPlatformProcess::CreateProc(*FUnrealEdMisc::Get().GetExecutableForCommandlets(), *Arguments, false, true,
	                                       true, nullptr, 0, *FPaths::ProjectDir(), WritePipe, nullptr, WritePipe);
	if (!Process.IsValid())
	{
		CloseProcess();
		ReportFailure(
		    LOCTEXT("LaunchFailed", "Could not start the packaging process. See the Output Log for details."));
		return;
	}
	PendingLog.Reset();
	Deadline = FPlatformTime::Seconds() + Request.TimeoutMinutes * 60.0;
	FNotificationInfo Info(Request.CookTarget ? FText::Format(LOCTEXT("Cooking", "Packaging Mod for {0}…"),
	                                                          CookTargetLabel(*Request.CookTarget))
	                                          : LOCTEXT("Packaging", "Packaging Mod…"));
	Info.bFireAndForget = false;
	Info.bUseThrobber = true;
	Info.bUseSuccessFailIcons = true;
	Info.ButtonDetails.Emplace(LOCTEXT("Cancel", "Cancel Packaging"), FText::GetEmpty(),
	                           FSimpleDelegate::CreateRaw(this, &FModPackageEditor::Cancel));
	Notification = FSlateNotificationManager::Get().AddNotification(Info);
	if (TSharedPtr<SNotificationItem> Item = Notification.Pin())
	{
		Item->SetCompletionState(SNotificationItem::CS_Pending);
	}
	TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FModPackageEditor::Tick), 0.1f);
	UE_LOG(LogModPackageEditor, Display, TEXT("Packaging %s. Log: %s"), *Request.ProjectName, *LogFile);
}

bool FModPackageEditor::Tick(float DeltaTime)
{
	(void)DeltaTime;
	PendingLog += FPlatformProcess::ReadPipe(ReadPipe);
	FString Line;
	while (PendingLog.Split(TEXT("\n"), &Line, &PendingLog))
	{
		Line.TrimEndInline();
		UE_LOG(LogModPackageEditor, Display, TEXT("%s"), *Line);
	}
	if (PendingLog.Len() > 32768)
	{
		UE_LOG(LogModPackageEditor, Display, TEXT("%s"), *PendingLog);
		PendingLog.Reset();
	}
	if (FPlatformProcess::IsProcRunning(Process))
	{
		if (FPlatformTime::Seconds() > Deadline)
		{
			FPlatformProcess::TerminateProc(Process, true);
			CloseProcess();
			Finish(
			    LOCTEXT("TimedOut", "Mod packaging timed out. The process was stopped. See the task log for details."),
			    false);
			TickHandle.Reset();
			return false;
		}
		return true;
	}
	int32 Code = 1;
	FPlatformProcess::GetProcReturnCode(Process, &Code);
	PendingLog += FPlatformProcess::ReadPipe(ReadPipe);
	if (!PendingLog.IsEmpty())
	{
		UE_LOG(LogModPackageEditor, Display, TEXT("%s"), *PendingLog);
	}
	CloseProcess();
	FString Text, Status, Artifact, Error;
	TSharedPtr<FJsonObject> Result;
	const bool bHasResult = FFileHelper::LoadFileToString(Text, *FPaths::Combine(WorkDirectory, TEXT("Result.json"))) &&
	                        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Result) &&
	                        Result.IsValid();
	if (bHasResult)
	{
		Result->TryGetStringField(TEXT("status"), Status);
		Result->TryGetStringField(TEXT("artifact"), Artifact);
		Result->TryGetStringField(TEXT("error"), Error);
	}
	const bool bSuccess = Code == 0 && Status == TEXT("Packaged") && FPaths::IsSamePath(Artifact, OutputFile) &&
	                      FPaths::FileExists(OutputFile);
	if (bSuccess)
	{
		Finish(FText::Format(LOCTEXT("Completed", "Mod packaged to {0}"), FText::FromString(OutputFile)), true);
	}
	else
	{
		UE_LOG(LogModPackageEditor, Error, TEXT("Mod packaging failed (%d): %s. Log: %s/Editor.log"), Code, *Error,
		       *WorkDirectory);
		Finish(LOCTEXT("Failed", "Mod packaging failed. See the Output Log for errors and the task log path."), false);
	}
	TickHandle.Reset();
	return false;
}

void FModPackageEditor::Cancel()
{
	if (!Process.IsValid())
	{
		return;
	}
	if (!FPlatformProcess::IsProcRunning(Process))
	{
		FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
		Tick(0.0f);
		return;
	}
	FPlatformProcess::TerminateProc(Process, true);
	FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
	TickHandle.Reset();
	CloseProcess();
	Finish(LOCTEXT("Cancelled", "Mod packaging cancelled. Task logs are in Saved/ModPackaging."), false);
}

void FModPackageEditor::CloseProcess()
{
	if (Process.IsValid())
	{
		FPlatformProcess::CloseProc(Process);
		Process.Reset();
	}
	FPlatformProcess::ClosePipe(ReadPipe, WritePipe);
	ReadPipe = nullptr;
	WritePipe = nullptr;
	PendingLog.Reset();
	if (!OutputFile.IsEmpty() && !WorkDirectory.IsEmpty())
	{
		const FString Partial = OutputFile + TEXT(".") + FPaths::GetCleanFilename(WorkDirectory) + TEXT(".partial");
		IFileManager::Get().Delete(*Partial, false, true, true);
	}
}

void FModPackageEditor::Finish(const FText& Message, bool bSuccess)
{
	if (TSharedPtr<SNotificationItem> Item = Notification.Pin())
	{
		const FString Directory = bSuccess ? FPaths::GetPath(OutputFile) : WorkDirectory;
		Item->SetHyperlink(FSimpleDelegate::CreateLambda([Directory] { FPlatformProcess::ExploreFolder(*Directory); }),
		                   bSuccess ? LOCTEXT("OpenOutput", "Open Output Folder")
		                            : LOCTEXT("OpenLogs", "Open Log Folder"));
		Item->SetText(Message);
		Item->SetCompletionState(bSuccess ? SNotificationItem::CS_Success : SNotificationItem::CS_Fail);
		Item->SetExpireDuration(bSuccess ? 8.0f : 15.0f);
		Item->ExpireAndFadeout();
	}
	Notification.Reset();
}
} // namespace Mod::Editor

#undef LOCTEXT_NAMESPACE
