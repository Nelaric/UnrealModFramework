// Copyright (c) 2026 Nelaric Contributors
#include "ModPackageBuilder.h"

#include "AssetRegistry/ARFilter.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Blueprint/BlueprintSupport.h"
#include "Dom/JsonObject.h"
#include "Engine/Blueprint.h"
#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Interfaces/IProjectManager.h"
#include "Internationalization/Regex.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/EngineVersion.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "ModPackagingSettings.h"
#include "ModProjectPackage.h"
#include "Modules/ModuleManager.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "UObject/Class.h"

#define LOCTEXT_NAMESPACE "ModPackageBuilder"

DEFINE_LOG_CATEGORY_STATIC(LogModPackaging, Log, All);

namespace Mod::Editor
{
namespace
{
constexpr uint64 MaxManifestSize = 1024 * 1024;
constexpr int32 MaxLifecycleClasses = 64;
FString FullPath(const FString& Path)
{
	FString Result = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir(), Path);
	FPaths::NormalizeFilename(Result);
	FPaths::CollapseRelativeDirectories(Result);
	return Result;
}

bool IsCommandArgument(const FString& Value)
{
	return !Value.Contains(TEXT("\"")) && !Value.Contains(TEXT("\r")) && !Value.Contains(TEXT("\n"));
}

bool Matches(const FString& Value, const TCHAR* Pattern)
{
	FRegexMatcher Matcher(FRegexPattern(Pattern), Value);
	return Matcher.FindNext() && Matcher.GetMatchBeginning() == 0 && Matcher.GetMatchEnding() == Value.Len();
}

FString JsonText(const TSharedRef<FJsonObject>& Object)
{
	FString Text;
	FJsonSerializer::Serialize(Object, TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text));
	return Text;
}

bool SaveJson(const FString& Path, const TSharedRef<FJsonObject>& Object)
{
	return FFileHelper::SaveStringToFile(JsonText(Object), *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}

bool ReadJson(FArchive& File, uint64 Size, TSharedPtr<FJsonObject>& OutObject)
{
	TArray<ANSICHAR> Bytes;
	Bytes.SetNumUninitialized(static_cast<int32>(Size));
	File.Serialize(Bytes.GetData(), Size);
	if (File.IsError() || Bytes.Contains(0))
	{
		return false;
	}
	const FUTF8ToTCHAR Text(Bytes.GetData(), Bytes.Num());
	return FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString(Text.Length(), Text.Get())), OutObject) &&
	       OutObject.IsValid();
}

FString SDKPluginDirectory()
{
	const auto Plugin = IPluginManager::Get().GetModuleOwnerPlugin(TEXT("DevelopmentEditor"));
	return Plugin ? FPaths::ConvertRelativePathToFull(Plugin->GetBaseDir()) : FString();
}

FString SDKContractFile(const FString& SDK)
{
	for (const TCHAR* Relative : {TEXT("Resources/SDKContract.json"), TEXT("Resources/SdkContract.json"),
	                              TEXT("Contract/SDKContract.json"), TEXT("Contract/SdkContract.json")})
	{
		const FString Candidate = SDK / Relative;
		if (FPaths::FileExists(Candidate))
		{
			return Candidate;
		}
	}
	return SDK / TEXT("Contract/SDKContract.json");
}

bool MatchContractSignature(FJsonObject& Entry, const FString& Expected)
{
	if (Entry.HasField(TEXT("signature")))
	{
		FString Current;
		return Entry.TryGetStringField(TEXT("signature"), Current) && Current == Expected;
	}
	Entry.SetStringField(TEXT("signature"), Expected);
	return true;
}

bool ValidateExtensionContracts(FJsonObject& Extensions)
{
	const FString ContractFile = SDKContractFile(SDKPluginDirectory());
	TUniquePtr<FArchive> File(IFileManager::Get().CreateFileReader(*ContractFile));
	TSharedPtr<FJsonObject> Contract;
	FString Format, Status;
	constexpr int64 MaxContractSize = 16 * 1024 * 1024;
	if (!File || File->TotalSize() <= 0 || File->TotalSize() > MaxContractSize ||
	    !ReadJson(*File, File->TotalSize(), Contract) || !Contract->TryGetStringField(TEXT("format"), Format) ||
	    Format != TEXT("UMF.SdkContract") || !Contract->TryGetStringField(TEXT("status"), Status) ||
	    Status != TEXT("Complete"))
	{
		UE_LOG(LogModPackaging, Error, TEXT("The supplied SDK contract is incomplete or invalid."));
		return false;
	}
	for (const TCHAR* Group : {TEXT("contracts"), TEXT("services"), TEXT("provides")})
	{
		const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
		if (!Extensions.TryGetArrayField(Group, Entries) || Entries->IsEmpty())
		{
			continue;
		}
		const bool bExtension = FCString::Strcmp(Group, TEXT("contracts")) == 0;
		const TArray<TSharedPtr<FJsonValue>>* Definitions = nullptr;
		if (!Contract->TryGetArrayField(bExtension ? TEXT("extensions") : TEXT("types"), Definitions))
		{
			return false;
		}
		for (const auto& Value : *Entries)
		{
			const auto Entry = Value->AsObject();
			FString Id;
			if (!Entry || !Entry->TryGetStringField(bExtension ? TEXT("id") : TEXT("typeId"), Id))
			{
				return false;
			}
			const auto* Match = Definitions->FindByPredicate(
			    [&Id](const auto& Definition)
			    {
				    const auto Object = Definition->AsObject();
				    FString Name;
				    return Object && Object->TryGetStringField(TEXT("id"), Name) && Name == Id;
			    });
			FString Signature;
			if (!Match ||
			    !(*Match)->AsObject()->TryGetStringField(bExtension ? TEXT("signatureHash") : TEXT("serviceSignature"),
			                                             Signature) ||
			    !MatchContractSignature(*Entry, Signature))
			{
				UE_LOG(LogModPackaging, Error, TEXT("%s [%s] does not match the SDK signature."), Group, *Id);
				return false;
			}
		}
	}
	return true;
}

bool ReadExtensionManifest(const FModPackageRequest& Request, const TMap<FName, FString>& Migrated,
                           TSharedPtr<FJsonObject>& Extensions)
{
	if (Request.ExtensionsFile.IsEmpty())
	{
		return true;
	}
	double Version = 0;
	TUniquePtr<FArchive> File(IFileManager::Get().CreateFileReader(*Request.ExtensionsFile));
	if (!File || File->TotalSize() <= 0 || File->TotalSize() > MaxManifestSize ||
	    !ReadJson(*File, File->TotalSize(), Extensions) ||
	    !Extensions->TryGetNumberField(TEXT("schemaVersion"), Version) || (Version != 1 && Version != 2))
	{
		return false;
	}
	for (const auto& Field : Extensions->Values)
	{
		if (Field.Key == TEXT("schemaVersion"))
		{
			continue;
		}
		const bool bContent = Field.Key == TEXT("content");
		const bool bPatch = Field.Key == TEXT("patches");
		const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
		if ((!bContent && !bPatch && Field.Key != TEXT("dependencies") && Field.Key != TEXT("services") &&
		     Field.Key != TEXT("contracts") &&
		     !(Version == 2 && (Field.Key == TEXT("provides") || Field.Key == TEXT("incompatible") ||
		                        Field.Key == TEXT("requiredGrants")))) ||
		    !Field.Value->TryGetArray(Entries) || Entries->Num() > 256)
		{
			return false;
		}
		for (const auto& Value : *Entries)
		{
			const TSharedPtr<FJsonObject>* Entry = nullptr;
			if (!Value->TryGetObject(Entry))
			{
				return false;
			}
			if (!bContent && !bPatch)
			{
				continue;
			}
			const TCHAR* Key = TEXT("asset");
			bool bClassPath = false;
			if (bPatch)
			{
				const bool bActor = (*Entry)->HasField(TEXT("actorClass"));
				const bool bComponent = (*Entry)->HasField(TEXT("componentClass"));
				const bool bData = (*Entry)->HasField(TEXT("dataAsset"));
				FString DataId;
				if (static_cast<int>(bActor) + static_cast<int>(bComponent) + static_cast<int>(bData) != 1 ||
				    (Version == 1 && !bActor) || ((*Entry)->HasField(TEXT("dataId")) != bData) ||
				    (bData && (!(*Entry)->TryGetStringField(TEXT("dataId"), DataId) || DataId.IsEmpty())))
				{
					return false;
				}
				Key = bActor ? TEXT("actorClass") : bComponent ? TEXT("componentClass") : TEXT("dataAsset");
				bClassPath = !bData;
			}
			FString Path, Action;
			if (bContent && (*Entry)->TryGetStringField(TEXT("action"), Action) && Action == TEXT("disable"))
			{
				if ((*Entry)->HasField(Key))
				{
					return false;
				}
				continue;
			}
			if (!(*Entry)->TryGetStringField(Key, Path) || !FPackageName::IsValidObjectPath(Path) ||
			    Path.Contains(TEXT(":")))
			{
				return false;
			}
			const FString Package = FPackageName::ObjectPathToPackageName(Path);
			if (const FString* Moved = Migrated.Find(FName(Package)))
			{
				Path = *Moved + Path.Mid(Package.Len());
				(*Entry)->SetStringField(Key, Path);
			}
			if (!Path.StartsWith(TEXT("/") + Request.PluginName + TEXT("/"), ESearchCase::CaseSensitive) ||
			    (bClassPath && !Path.EndsWith(TEXT("_C"))))
			{
				return false;
			}
		}
	}
	return ValidateExtensionContracts(*Extensions);
}

bool CollectLifecycleClasses(const FString& Root, const TMap<FName, FString>& MigratedPackages, bool bHasExtensions,
                             TArray<TSharedPtr<FJsonValue>>& Classes)
{
	const UClass* Lifecycle = FindObject<UClass>(nullptr, TEXT("/Script/ModLoader.ModInstance"));
	const UClass* Behavior = FindObject<UClass>(nullptr, TEXT("/Script/ModLoader.ModBehavior"));
	if (!Lifecycle && !Behavior)
	{
		return true;
	}
	IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	Registry.ScanPathsSynchronous({Root});
	TSet<FTopLevelAssetPath> Derived;
	if (Lifecycle)
	{
		Registry.GetDerivedClassNames({Lifecycle->GetClassPathName()}, {}, Derived);
	}
	TSet<FTopLevelAssetPath> BehaviorClasses;
	if (Behavior)
	{
		Registry.GetDerivedClassNames({Behavior->GetClassPathName()}, {}, BehaviorClasses);
	}
	FARFilter Filter;
	Filter.PackagePaths.Add(FName(*Root));
	Filter.ClassPaths.Add(UBlueprint::StaticClass()->GetClassPathName());
	Filter.bRecursivePaths = true;
	Filter.bRecursiveClasses = true;
	TArray<FAssetData> Assets;
	if (!Registry.GetAssets(Filter, Assets))
	{
		return false;
	}
	TSet<FString> Paths;
	for (const FAssetData& Asset : Assets)
	{
		FString GeneratedClass;
		uint32 Flags = 0;
		Asset.GetTagValue(FBlueprintTags::ClassFlags, Flags);
		if ((Flags & (CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists)) != 0 ||
		    !Asset.GetTagValue(FBlueprintTags::GeneratedClassPath, GeneratedClass))
		{
			continue;
		}
		FString Path = FPackageName::ExportTextPathToObjectPath(GeneratedClass);
		const FTopLevelAssetPath ClassPath(Path);
		const bool bBehavior = BehaviorClasses.Contains(ClassPath);
		if (bBehavior || Derived.Contains(ClassPath))
		{
			if (bBehavior && !bHasExtensions)
			{
				UE_LOG(LogModPackaging, Error, TEXT("Select an extension manifest for Mod behavior Blueprint %s."),
				       *Path);
				return false;
			}
			FString NativeParent;
			if (!bHasExtensions && Asset.GetTagValue(FBlueprintTags::NativeParentClassPath, NativeParent))
			{
				NativeParent = FPackageName::ExportTextPathToObjectPath(NativeParent);
				const UClass* Parent = FindObject<UClass>(nullptr, *NativeParent);
				if (Parent && Parent->HasMetaData(TEXT("ModBehavior")))
				{
					UE_LOG(LogModPackaging, Error, TEXT("Select an extension manifest for Mod behavior Blueprint %s."),
					       *Path);
					return false;
				}
			}
			if (const FString* Migrated = MigratedPackages.Find(Asset.PackageName))
			{
				Path = *Migrated + Path.Mid(Asset.PackageName.ToString().Len());
			}
			Paths.Add(MoveTemp(Path));
		}
	}
	if (Paths.Num() > MaxLifecycleClasses)
	{
		return false;
	}
	TArray<FString> Sorted = Paths.Array();
	Sorted.Sort([](const FString& Left, const FString& Right)
	            { return Left.Compare(Right, ESearchCase::CaseSensitive) < 0; });
	for (FString& Path : Sorted)
	{
		Classes.Add(MakeShared<FJsonValueString>(MoveTemp(Path)));
	}
	return true;
}

} // namespace

TSharedRef<FJsonObject> FModPackageRequest::ToJson() const
{
	const auto Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("format"), TEXT("UMF.ModPackageBuildRequest"));
	Json->SetNumberField(TEXT("schemaVersion"), 5);
	Json->SetBoolField(TEXT("packageProject"), bPackageProject);
	Json->SetStringField(TEXT("pluginName"), PluginName);
	Json->SetStringField(TEXT("modVersion"), ModVersion);
	Json->SetStringField(TEXT("extensionsFile"), ExtensionsFile);
	Json->SetStringField(TEXT("outputFile"), OutputFile);
	Json->SetNumberField(TEXT("timeoutMinutes"), TimeoutMinutes);
	return Json;
}

bool FModPackageRequest::FromSettings(const UModPackagingSettings& Settings, FModPackageRequest& OutRequest,
                                      FText& OutError)
{
	OutRequest.bPackageProject = Settings.bPackageProjectContent;
	OutRequest.PluginName =
	    Settings.bPackageProjectContent ? FPaths::GetBaseFilename(FPaths::GetProjectFilePath()) : Settings.PluginName;
	OutRequest.ExtensionsFile =
	    Settings.ExtensionsFile.FilePath.IsEmpty() ? FString() : FullPath(Settings.ExtensionsFile.FilePath);
	OutRequest.ModVersion = Settings.ModVersion;
	OutRequest.TimeoutMinutes = Settings.TimeoutMinutes;
	OutRequest.OutputFile =
	    Settings.ResolveOutputDirectory() / (OutRequest.PluginName + TEXT("-") + OutRequest.ModVersion + TEXT(".mod"));
	return OutRequest.Validate(OutError);
}

bool FModPackageRequest::Read(const FString& File, FModPackageRequest& OutRequest, FText& OutError)
{
	TSharedPtr<FJsonObject> Json;
	FString Format;
	double Schema = 0, Timeout = 0;
	TUniquePtr<FArchive> Input(IFileManager::Get().CreateFileReader(*File));
	if (!Input || Input->TotalSize() <= 0 || Input->TotalSize() > MaxManifestSize ||
	    !ReadJson(*Input, Input->TotalSize(), Json) || Json->Values.Num() != 8 ||
	    !Json->TryGetStringField(TEXT("format"), Format) || Format != TEXT("UMF.ModPackageBuildRequest") ||
	    !Json->TryGetNumberField(TEXT("schemaVersion"), Schema) || Schema != 5 ||
	    !Json->TryGetBoolField(TEXT("packageProject"), OutRequest.bPackageProject) ||
	    !Json->TryGetStringField(TEXT("pluginName"), OutRequest.PluginName) ||
	    !Json->TryGetStringField(TEXT("modVersion"), OutRequest.ModVersion) ||
	    !Json->TryGetStringField(TEXT("extensionsFile"), OutRequest.ExtensionsFile) ||
	    !Json->TryGetStringField(TEXT("outputFile"), OutRequest.OutputFile) ||
	    !Json->TryGetNumberField(TEXT("timeoutMinutes"), Timeout) || !FMath::IsFinite(Timeout) || Timeout < 1 ||
	    Timeout > 1440 || Timeout != static_cast<int32>(Timeout))
	{
		OutError = LOCTEXT("InvalidRequest", "需要完整的版本 5 Mod 打包请求。");
		return false;
	}
	OutRequest.TimeoutMinutes = static_cast<int32>(Timeout);
	OutRequest.OutputFile = FullPath(OutRequest.OutputFile);
	if (!OutRequest.ExtensionsFile.IsEmpty())
	{
		OutRequest.ExtensionsFile = FullPath(OutRequest.ExtensionsFile);
	}
	return OutRequest.Validate(OutError);
}

bool FModPackageRequest::Validate(FText& OutError) const
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(PluginName);
	FString ContentDirectory;
	if (!Matches(PluginName, TEXT("[A-Za-z][A-Za-z0-9_]{0,63}")))
	{
		OutError = LOCTEXT("BadName", "工程或内容插件名称须以字母开头，且最多包含 64 个字母、数字或下划线。");
		return false;
	}
	if (bPackageProject)
	{
		if (!IProjectManager::Get().GetCurrentProject() || Plugin ||
		    PluginName != FPaths::GetBaseFilename(FPaths::GetProjectFilePath()))
		{
			OutError = LOCTEXT("BadProject", "请打开要打包的工程。工程名须有独立包根。");
			return false;
		}
		ContentDirectory = FPaths::ProjectContentDir();
	}
	else
	{
		if (!Plugin || !Plugin->IsEnabled() || Plugin->GetType() != EPluginType::Project ||
		    !Plugin->CanContainContent() || !Plugin->GetDescriptor().Modules.IsEmpty() ||
		    !IsCommandArgument(Plugin->GetDescriptorFileName()))
		{
			OutError = LOCTEXT("BadPlugin", "请选择已启用且不包含 C++ 模块的项目内容插件。");
			return false;
		}
		FConfigFile PluginConfig;
		PluginConfig.Read(
		    *FPaths::Combine(Plugin->GetBaseDir(), TEXT("Config"), TEXT("Default") + PluginName + TEXT(".ini")));
		bool bRemapContent = false;
		PluginConfig.GetBool(TEXT("PluginSettings"), TEXT("RemapPluginContentToGame"), bRemapContent);
		if (bRemapContent)
		{
			OutError = LOCTEXT("RemappedPlugin", "Mod 必须保留自己的包路径，请关闭 RemapPluginContentToGame。");
			return false;
		}
		ContentDirectory = Plugin->GetContentDir();
	}
	if (!Matches(ModVersion, TEXT("(0|[1-9][0-9]*)\\.(0|[1-9][0-9]*)\\.(0|[1-9][0-9]*)")) || ModVersion.Len() > 64)
	{
		OutError = LOCTEXT("BadVersion", "Mod 版本应为三段数字，例如 1.0.0。");
		return false;
	}
	const FString SDK = SDKPluginDirectory();
	const FString Resources = SDK / TEXT("Resources");
	if (!PLATFORM_WINDOWS && !PLATFORM_MAC)
	{
		OutError = LOCTEXT("UnsupportedHost", "请在 Windows 或 macOS 上使用相应的游戏 SDK 打包。");
		return false;
	}
	if (SDK.IsEmpty() || !FPaths::FileExists(Resources / TEXT("PackagingSDK.json")) ||
	    !FPaths::FileExists(SDKContractFile(SDK)) || !FPaths::FileExists(Resources / TEXT("Package.py")))
	{
		OutError = LOCTEXT("MissingReleaseSDK", "请安装包含本机打包资源的游戏发行 SDK。");
		return false;
	}
	if (TimeoutMinutes < 1 || TimeoutMinutes > 1440 || FPaths::GetExtension(OutputFile) != TEXT("mod") ||
	    !IsCommandArgument(OutputFile) || !IsCommandArgument(Resources) ||
	    !IsCommandArgument(FullPath(FPaths::GetProjectFilePath())) || FPaths::FileExists(OutputFile) ||
	    FPaths::IsUnderDirectory(OutputFile, FullPath(ContentDirectory)) ||
	    FPaths::IsUnderDirectory(OutputFile, Resources))
	{
		OutError =
		    LOCTEXT("BadOutput",
		            "请使用有效的输出目录和超时设置。已有同名包不会覆盖，且输出不能放在 Mod 内容或基础发布目录内。");
		return false;
	}
	TArray<FString> Assets;
	IFileManager::Get().FindFilesRecursive(Assets, *ContentDirectory, TEXT("*.uasset"), true, false);
	IFileManager::Get().FindFilesRecursive(Assets, *ContentDirectory, TEXT("*.umap"), true, false, false);
	if (Assets.IsEmpty())
	{
		OutError = LOCTEXT("NoAssets", "所选 Mod 来源中没有可烘焙的资产或地图。");
		return false;
	}
	return true;
}

bool FModPackageBuilder::Build(const FModPackageRequest& Request, const FString& WorkDirectory,
                               TSharedRef<FJsonObject> OutResult)
{
	auto Fail = [&OutResult](const FString& Message)
	{
		UE_LOG(LogModPackaging, Error, TEXT("%s"), *Message);
		OutResult->SetStringField(TEXT("error"), Message);
		return false;
	};
	FText Error;
	if (!Request.Validate(Error))
	{
		return Fail(Error.ToString());
	}
	const FString JobPath = WorkDirectory / TEXT("PackageJob.json");
	if (!IsCommandArgument(WorkDirectory) || FPaths::FileExists(JobPath))
	{
		return Fail(TEXT("Use a new private directory for each packaging request."));
	}
	const double Deadline = FPlatformTime::Seconds() + Request.TimeoutMinutes * 60.0;
	FProjectModStage ProjectStage;
	if (Request.bPackageProject && !StageProjectContent(Request, WorkDirectory, ProjectStage))
	{
		return Fail(TEXT("Could not prepare the project assets for DLC cooking."));
	}
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(Request.PluginName);
	TSharedPtr<FJsonObject> Extensions;
	if (!ReadExtensionManifest(Request, ProjectStage.MigratedPackages, Extensions))
	{
		return Fail(TEXT("Invalid extension manifest, SDK contract, or asset path."));
	}
	TArray<TSharedPtr<FJsonValue>> LifecycleClasses;
	const FString SourceRoot = Request.bPackageProject ? TEXT("/Game") : TEXT("/") + Request.PluginName;
	if (!CollectLifecycleClasses(SourceRoot, ProjectStage.MigratedPackages, Extensions.IsValid(), LifecycleClasses))
	{
		return Fail(TEXT("Could not collect up to 64 Mod lifecycle and behavior Blueprints."));
	}
	const FString Source = Request.bPackageProject ? FPaths::ProjectDir() : Plugin->GetBaseDir();
	const auto Logical = MakeShared<FJsonObject>();
	Logical->SetStringField(TEXT("pluginName"), Request.PluginName);
	Logical->SetStringField(TEXT("version"), Request.ModVersion);
	Logical->SetStringField(TEXT("engineVersion"), FEngineVersion::Current().ToString());
	Logical->SetArrayField(TEXT("lifecycleClasses"), MoveTemp(LifecycleClasses));
	if (Extensions)
	{
		Logical->SetObjectField(TEXT("extensions"), Extensions);
	}
	const auto Job = MakeShared<FJsonObject>();
	Job->SetObjectField(TEXT("mod"), Logical);
	Job->SetStringField(TEXT("content"), Request.bPackageProject
	                                         ? ProjectStage.ContentDirectory
	                                         : FPaths::ConvertRelativePathToFull(Plugin->GetContentDir()));
	Job->SetStringField(TEXT("native"), FPaths::ConvertRelativePathToFull(Source / TEXT("Native")));
	Job->SetStringField(TEXT("source"), FPaths::ConvertRelativePathToFull(Source / TEXT("Source")));
	Job->SetStringField(TEXT("output"), Request.OutputFile);
	const FString Engine = FPaths::ConvertRelativePathToFull(FPaths::EngineDir());
	Job->SetStringField(TEXT("engine"), Engine);
	if (!SaveJson(JobPath, Job))
	{
		return Fail(TEXT("Could not save the packaging request."));
	}
#if PLATFORM_WINDOWS
	const TCHAR* Interpreter = TEXT("Win64/python.exe");
#elif PLATFORM_MAC
	const TCHAR* Interpreter = TEXT("Mac/bin/python3");
#else
	const TCHAR* Interpreter = TEXT("Linux/bin/python3");
#endif
	const FString Python = Engine / TEXT("Binaries/ThirdParty/Python3") / Interpreter;
	const FString Package = SDKPluginDirectory() / TEXT("Resources/Package.py");
	const bool bSuccess =
	    FPaths::FileExists(Python) &&
	    RunPackagingProcess(Python, FString::Printf(TEXT("-E -S -B -X utf8 \"%s\" \"%s\""), *Package, *JobPath),
	                        Deadline);
	TSharedPtr<FJsonObject> Response;
	FString Text, Message, Digest;
	if (!FFileHelper::LoadFileToString(Text, *(WorkDirectory / TEXT("Response.json"))) ||
	    !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Response) || !Response)
	{
		return Fail(TEXT("Local SDK packaging did not finish. Check the Editor log, bundled Python and timeout."));
	}
	if (!bSuccess || !Response->TryGetStringField(TEXT("sha256"), Digest) || !FPaths::FileExists(Request.OutputFile))
	{
		Response->TryGetStringField(TEXT("error"), Message);
		return Fail(Message.IsEmpty() ? TEXT("Local SDK packaging produced no package.") : Message);
	}
	OutResult->SetStringField(TEXT("artifact"), Request.OutputFile);
	OutResult->SetStringField(TEXT("sha256"), Digest);
	OutResult->SetNumberField(TEXT("size"), IFileManager::Get().FileSize(*Request.OutputFile));
	OutResult->SetBoolField(TEXT("shippingValidated"), false);
	return true;
}
} // namespace Mod::Editor

#undef LOCTEXT_NAMESPACE
