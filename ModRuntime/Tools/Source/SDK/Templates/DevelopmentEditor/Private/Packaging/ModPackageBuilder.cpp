// Copyright (c) 2026 Nelaric Contributors
/** @file ModPackageBuilder.cpp
 * @brief Converts one project snapshot into a portable Mod archive.
 */
#include "ModPackageBuilder.h"

#include "ModContentCompiler/ModContentCompiler.h"
#include "ModPackageFormat.h"
#include "ModPackageImplementations.h"

#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Interfaces/IPluginManager.h"
#include "Interfaces/IProjectManager.h"
#include "Internationalization/Regex.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "ModArchiveWriter.h"
#include "ModNativeCompile.h"
#include "ModNativeSources.h"
#include "ModPortableContent.h"
#include "ModProjectPackage.h"
#include "ModSdkPackageData.h"
#include "Serialization/JsonSerializer.h"
#include "Templates/Tuple.h"

#define LOCTEXT_NAMESPACE "ModPackageBuilder"

DEFINE_LOG_CATEGORY_STATIC(LogModPackaging, Log, All);

namespace Mod::Editor
{
namespace
{
using PackageWire::MaxManifestSize;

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

FString NextModVersion(const FString& Directory, const FString& ProjectName)
{
	const FString Prefix = ProjectName + TEXT("-");
	TArray<FString> ExistingPackages;
	IFileManager::Get().FindFiles(ExistingPackages, *(Directory / (Prefix + TEXT("*.mod"))), true, false);

	auto Latest = MakeTuple(1, 0, 0);
	bool bAdvance = false;
	for (const FString& File : ExistingPackages)
	{
		FString Version = FPaths::GetBaseFilename(File).RightChop(Prefix.Len());
		// Count releases from older SDKs, even when the original target is no longer supported.
		int32 Separator = INDEX_NONE;
		if (Version.FindChar(TEXT('-'), Separator))
		{
			const FString Suffix = Version.Mid(Separator + 1);
			if (!Matches(Suffix, TEXT("[A-Za-z0-9]+-(x64|arm64)")))
			{
				continue;
			}
			Version.LeftInline(Separator);
		}
		if (!Matches(Version, TEXT("(0|[1-9][0-9]{0,8})\\.(0|[1-9][0-9]{0,8})\\.(0|[1-9][0-9]{0,8})")))
		{
			continue;
		}
		TArray<FString> Parts;
		Version.ParseIntoArray(Parts, TEXT("."));
		const auto Existing =
		    MakeTuple(FCString::Atoi(*Parts[0]), FCString::Atoi(*Parts[1]), FCString::Atoi(*Parts[2]));
		if (Existing >= Latest)
		{
			bAdvance = true;
			Latest = Existing;
		}
	}

	int32 Major = Latest.Get<0>();
	int32 Minor = Latest.Get<1>();
	int32 Patch = Latest.Get<2>();
	constexpr int32 MaxComponent = 999999999;
	if (bAdvance && ++Patch > MaxComponent)
	{
		Patch = 0;
		if (++Minor > MaxComponent)
		{
			Minor = 0;
			if (++Major > MaxComponent)
			{
				return {};
			}
		}
	}
	return FString::Printf(TEXT("%d.%d.%d"), Major, Minor, Patch);
}

bool ReadProjectMetadata(const FString& Filename, TSharedPtr<FJsonObject>& OutObject)
{
	TUniquePtr<FArchive> File(IFileManager::Get().CreateFileReader(*Filename));
	const int64 Size = File ? File->TotalSize() : 0;
	if (Size <= 0 || Size > MaxManifestSize)
	{
		return false;
	}
	TArray<uint8> Bytes;
	Bytes.SetNumUninitialized(static_cast<int32>(Size));
	File->Serialize(Bytes.GetData(), Size);
	return !File->IsError() && PackageWire::ReadMetadataObject(Bytes, OutObject);
}

// Validate the old request against the game catalog, independently of
// the authoring machine. A valid target never selects a packaging backend.
bool IsLegacyCookTarget(const FString& Name)
{
	if (Name.IsEmpty())
	{
		return true;
	}
	for (const auto& Target : PackageWire::SupportedCookTargets)
	{
		if (Name.Equals(Target.Name(), ESearchCase::CaseSensitive))
		{
			return true;
		}
	}
	return false;
}

FString SDKPluginDirectory()
{
	const auto Plugin = IPluginManager::Get().GetModuleOwnerPlugin(TEXT("DevelopmentEditor"));
	return Plugin ? FPaths::ConvertRelativePathToFull(Plugin->GetBaseDir()) : FString();
}

TSharedPtr<FJsonObject> ReadAuthorSettings()
{
	FString Text;
	for (const char* Chunk : AuthorSettings)
	{
		Text += UTF8_TO_TCHAR(Chunk);
	}
	if (Text.IsEmpty())
	{
		return {};
	}
	TSharedPtr<FJsonObject> Settings;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Settings) || !Settings ||
	    !Settings->HasTypedField<EJson::Object>(TEXT("gameProject")) ||
	    !Settings->HasTypedField<EJson::String>(TEXT("sdkVersion")))
	{
		return {};
	}
	return Settings;
}

TSharedRef<FJsonObject> MakeGameIdentity(const FJsonObject& Settings)
{
	const auto& Game = *Settings.GetObjectField(TEXT("gameProject"));
	const FString SDKVersion = Settings.GetStringField(TEXT("sdkVersion"));
	FString BaseVersion, GameId, Name;
	FGuid ProjectId;
	Game.TryGetStringField(TEXT("version"), BaseVersion);
	Game.TryGetStringField(TEXT("projectId"), GameId);
	Game.TryGetStringField(TEXT("projectName"), Name);
	GameId = FGuid::Parse(GameId, ProjectId) && ProjectId.IsValid() ? ProjectId.ToString(EGuidFormats::Digits).ToLower()
	                                                                : Name.ToLower();
	if (!Matches(BaseVersion, TEXT("[A-Za-z0-9][A-Za-z0-9_.-]{0,127}")))
	{
		BaseVersion = SDKVersion;
	}
	const auto Identity = MakeShared<FJsonObject>();
	Identity->SetStringField(TEXT("gameProjectId"), GameId);
	Identity->SetStringField(TEXT("baseReleaseVersion"), BaseVersion);
	Identity->SetStringField(TEXT("sdkVersion"), SDKVersion);
	return Identity;
}

bool SetWasmProgram(const FJsonObject& Settings, FJsonObject& Manifest)
{
	const TSharedPtr<FJsonObject>* Wasm = nullptr;
	FString Target, Module;
	double Version = 0;
	if (!Settings.TryGetObjectField(TEXT("wasm"), Wasm) || !*Wasm ||
	    !PackageWire::ReadToken(**Wasm, TEXT("target"), Target) ||
	    !PackageWire::ReadToken(**Wasm, TEXT("module"), Module) ||
	    !(*Wasm)->HasTypedField<EJson::Number>(TEXT("version")) ||
	    !(*Wasm)->TryGetNumberField(TEXT("version"), Version))
	{
		return false;
	}
	// Use the SDK's wasmProgram descriptor without its author-only toolchain and header paths.
	const auto Program = MakeShared<FJsonObject>();
	Program->SetStringField(TEXT("target"), Target);
	Program->SetNumberField(TEXT("abiVersion"), Version);
	Program->SetStringField(TEXT("module"), Module);
	Manifest.SetObjectField(TEXT("wasmProgram"), Program);
	return PackageWire::ValidWasmProgram(Manifest);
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

bool ValidateExtensionContracts(FJsonObject& Extensions, const FJsonObject& Contract)
{
	for (const TCHAR* Group : {TEXT("contracts"), TEXT("services"), TEXT("provides")})
	{
		const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
		if (!Extensions.TryGetArrayField(Group, Entries) || Entries->IsEmpty())
		{
			continue;
		}
		const bool bExtension = FCString::Strcmp(Group, TEXT("contracts")) == 0;
		const TArray<TSharedPtr<FJsonValue>>* Definitions = nullptr;
		if (!Contract.TryGetArrayField(bExtension ? TEXT("extensions") : TEXT("types"), Definitions))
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

bool NormalizeModReference(FJsonObject& Entry, const FGuid& Self, bool bService, TSet<FGuid>& References)
{
	const TCHAR* Key = bService ? TEXT("provider") : TEXT("guid");
	if (Entry.HasField(TEXT("modId")))
	{
		return false;
	}
	FString Text;
	FGuid Guid;
	if (!Entry.HasTypedField<EJson::String>(Key) || !Entry.TryGetStringField(Key, Text) || !ParseModGuid(Text, Guid) ||
	    Guid == Self || (!bService && References.Contains(Guid)))
	{
		return false;
	}
	if (!bService)
	{
		References.Add(Guid);
	}
	Entry.SetStringField(bService ? TEXT("provider") : TEXT("guid"), Guid.ToString(EGuidFormats::DigitsLower));
	return true;
}

bool RemapExtensionAsset(FJsonObject& Entry, const FProjectModStage& Stage, bool bPatch)
{
	const TCHAR* Key = TEXT("asset");
	bool bClassPath = false;
	if (bPatch)
	{
		const bool bActor = Entry.HasField(TEXT("actorClass"));
		const bool bComponent = Entry.HasField(TEXT("componentClass"));
		const bool bData = Entry.HasField(TEXT("dataAsset"));
		FString DataId;
		if (static_cast<int>(bActor) + static_cast<int>(bComponent) + static_cast<int>(bData) != 1 ||
		    Entry.HasField(TEXT("dataId")) != bData ||
		    (bData && (!Entry.TryGetStringField(TEXT("dataId"), DataId) || DataId.IsEmpty())))
		{
			return false;
		}
		Key = bActor ? TEXT("actorClass") : bComponent ? TEXT("componentClass") : TEXT("dataAsset");
		bClassPath = !bData;
	}
	else
	{
		FString Action;
		if (Entry.TryGetStringField(TEXT("action"), Action) && Action == TEXT("disable"))
		{
			return !Entry.HasField(Key);
		}
	}
	FString Path;
	if (!Entry.TryGetStringField(Key, Path) || !Stage.RemapObjectPath(Path) ||
	    (bClassPath && !Path.EndsWith(TEXT("_C"))))
	{
		return false;
	}
	Entry.SetStringField(Key, Path);
	return true;
}

bool ReadExtensionManifest(const FString& Filename, const FProjectModStage& Stage, TSharedPtr<FJsonObject>& Extensions)
{
	if (Filename.IsEmpty())
	{
		return true;
	}
	double Version = 0;
	if (!ReadProjectMetadata(Filename, Extensions) || !Extensions->TryGetNumberField(TEXT("schemaVersion"), Version) ||
	    Version != 3)
	{
		return false;
	}

	bool bHasEntries = false;
	for (const auto& Field : Extensions->Values)
	{
		if (Field.Key == TEXT("schemaVersion"))
		{
			continue;
		}
		const bool bContent = Field.Key == TEXT("content");
		const bool bPatch = Field.Key == TEXT("patches");
		const bool bService = Field.Key == TEXT("services");
		const bool bReference = Field.Key == TEXT("dependencies") || Field.Key == TEXT("incompatible");
		const bool bOther =
		    Field.Key == TEXT("contracts") || Field.Key == TEXT("provides") || Field.Key == TEXT("requiredGrants");
		const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
		if ((!bContent && !bPatch && !bService && !bReference && !bOther) || !Field.Value->TryGetArray(Entries) ||
		    Entries->Num() > 256)
		{
			return false;
		}

		TSet<FGuid> References;
		for (const auto& Value : *Entries)
		{
			const TSharedPtr<FJsonObject>* Entry = nullptr;
			if (!Value->TryGetObject(Entry) || !*Entry)
			{
				return false;
			}
			if ((bReference || bService) && !NormalizeModReference(**Entry, Stage.Guid, bService, References))
			{
				UE_LOG(LogModPackaging, Error,
				       TEXT("Expected a distinct Mod GUID for a dependency, conflict or service provider."));
				return false;
			}
			if ((bContent || bPatch) && !RemapExtensionAsset(**Entry, Stage, bPatch))
			{
				return false;
			}
			bHasEntries = true;
		}
	}
	if (!bHasEntries)
	{
		Extensions.Reset();
		return true;
	}
	Extensions->SetNumberField(TEXT("schemaVersion"), 3);
	return true;
}

// Implementations belong to the shared manifest. Extensions keeps its existing independently versioned schema.
bool TakeWasmImplementations(FJsonObject& Generated, TArray<TSharedPtr<FJsonValue>>& Out)
{
	const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
	if (!Generated.TryGetArrayField(TEXT("implementations"), Entries) ||
	    Entries->Num() > PackageWire::MaxImplementations)
	{
		return false;
	}
	for (const auto& Entry : *Entries)
	{
		const TSharedPtr<FJsonObject>* Item = nullptr;
		FString Kind;
		if (!Entry || !Entry->TryGetObject(Item) || !*Item ||
		    !PackageWire::ReadToken(**Item, TEXT("executorKind"), Kind) ||
		    !Kind.Equals(TEXT("Wasm"), ESearchCase::CaseSensitive))
		{
			return false;
		}
	}
	Out = *Entries;
	Generated.RemoveField(TEXT("implementations"));
	return true;
}

} // namespace

TSharedRef<FJsonObject> FModPackageRequest::ToJson() const
{
	const auto Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("format"), TEXT("UMF.ModPackageBuildRequest"));
	Json->SetNumberField(TEXT("schemaVersion"), 0);
	Json->SetBoolField(TEXT("packageProject"), true);
	Json->SetStringField(TEXT("pluginName"), ProjectName);
	Json->SetStringField(TEXT("modVersion"), ModVersion);
	Json->SetStringField(TEXT("extensionsFile"), ExtensionsFile);
	Json->SetStringField(TEXT("outputFile"), OutputFile);
	Json->SetNumberField(TEXT("timeoutMinutes"), TimeoutMinutes);
	return Json;
}

bool FModPackageRequest::ForProject(FModPackageRequest& OutRequest, FText& OutError)
{
	OutRequest = FModPackageRequest{};
	OutRequest.ProjectName = FPaths::GetBaseFilename(FPaths::GetProjectFilePath());
	const FString Extensions = FullPath(TEXT("Extensions.json"));
	if (FPaths::FileExists(Extensions))
	{
		OutRequest.ExtensionsFile = Extensions;
	}
	const FString Directory = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("PackagedMods"));
	OutRequest.ModVersion = NextModVersion(Directory, OutRequest.ProjectName);
	if (OutRequest.ModVersion.IsEmpty())
	{
		OutError = LOCTEXT("VersionExhausted", "无法为此工程分配更高的 Mod 版本。");
		return false;
	}
	OutRequest.OutputFile = Directory / (OutRequest.ProjectName + TEXT("-") + OutRequest.ModVersion + TEXT(".mod"));
	return OutRequest.Validate(OutError);
}

bool FModPackageRequest::Read(const FString& File, FModPackageRequest& OutRequest, FText& OutError)
{
	TSharedPtr<FJsonObject> Json;
	if (!ReadProjectMetadata(File, Json))
	{
		OutError = LOCTEXT("InvalidRequestFile", "无法读取 Mod 打包请求。请检查 JSON 文件。");
		return false;
	}
	// Discard the legacy declaration before decoding the portable request.
	// Keep the same strict field count for both forms.
	if (Json->HasField(TEXT("cookTarget")))
	{
		if (!Json->HasTypedField<EJson::String>(TEXT("cookTarget")) ||
		    !IsLegacyCookTarget(Json->GetStringField(TEXT("cookTarget"))))
		{
			OutError = LOCTEXT("LegacyTarget", "旧请求的 cookTarget 必须是空字符串或受支持的游戏目标。");
			return false;
		}
		Json->RemoveField(TEXT("cookTarget"));
	}

	FModPackageRequest Request;
	if (Json->Values.Num() != 8 || !Json->HasTypedField<EJson::String>(TEXT("format")) ||
	    !Json->GetStringField(TEXT("format")).Equals(TEXT("UMF.ModPackageBuildRequest"), ESearchCase::CaseSensitive) ||
	    !Json->HasTypedField<EJson::Number>(TEXT("schemaVersion")) ||
	    Json->GetNumberField(TEXT("schemaVersion")) != 0 ||
	    !Json->HasTypedField<EJson::Boolean>(TEXT("packageProject")) ||
	    !PackageWire::ReadToken(*Json, TEXT("pluginName"), Request.ProjectName) ||
	    !PackageWire::ReadToken(*Json, TEXT("modVersion"), Request.ModVersion) ||
	    !Json->HasTypedField<EJson::String>(TEXT("extensionsFile")) ||
	    !Json->HasTypedField<EJson::String>(TEXT("outputFile")) ||
	    !Json->HasTypedField<EJson::Number>(TEXT("timeoutMinutes")))
	{
		OutError = LOCTEXT("InvalidRequest", "请提供完整的 Mod 打包请求。");
		return false;
	}
	if (!Json->GetBoolField(TEXT("packageProject")))
	{
		OutError = LOCTEXT("ProjectRequired", "请打开独立的 Mod 工程，并打包该工程。");
		return false;
	}
	const double Timeout = Json->GetNumberField(TEXT("timeoutMinutes"));
	if (!FMath::IsFinite(Timeout) || Timeout < 1 || Timeout > 1440 || Timeout != static_cast<int32>(Timeout))
	{
		OutError = LOCTEXT("InvalidTimeout", "打包超时时间须为 1 到 1440 之间的整数，单位为分钟。");
		return false;
	}
	Request.TimeoutMinutes = static_cast<int32>(Timeout);
	Request.OutputFile = FullPath(Json->GetStringField(TEXT("outputFile")));
	Request.ExtensionsFile = Json->GetStringField(TEXT("extensionsFile"));
	if (!Request.ExtensionsFile.IsEmpty())
	{
		Request.ExtensionsFile = FullPath(Request.ExtensionsFile);
	}
	if (!Request.Validate(OutError))
	{
		return false;
	}
	OutRequest = MoveTemp(Request);
	return true;
}

bool FModPackageRequest::Validate(FText& OutError) const
{
	if (!Matches(ProjectName, TEXT("[A-Za-z][A-Za-z0-9_]{0,63}")))
	{
		OutError = LOCTEXT("BadName", "Mod 工程名须以英文字母开头，且最多包含 64 个英文字母、数字或下划线。");
		return false;
	}
	if (!IProjectManager::Get().GetCurrentProject() || IPluginManager::Get().FindPlugin(ProjectName) ||
	    ProjectName != FPaths::GetBaseFilename(FPaths::GetProjectFilePath()))
	{
		OutError = LOCTEXT("BadProject", "请打开要打包的工程。工程名须有独立包根。");
		return false;
	}
	if (!Matches(ModVersion, TEXT("(0|[1-9][0-9]*)\\.(0|[1-9][0-9]*)\\.(0|[1-9][0-9]*)")) || ModVersion.Len() > 64)
	{
		OutError = LOCTEXT("BadVersion", "Mod 版本应为三段数字，例如 1.0.0。");
		return false;
	}
	const FString SDK = SDKPluginDirectory();
	const FString Resources = SDK / TEXT("Resources");
	if (!PLATFORM_WINDOWS && !PLATFORM_MAC && !PLATFORM_LINUX)
	{
		OutError = LOCTEXT("UnsupportedHost", "请在 Windows、macOS 或 Linux 上使用相应的游戏 SDK 打包。");
		return false;
	}
	if (SDK.IsEmpty() || !ReadAuthorSettings().IsValid())
	{
		OutError = LOCTEXT("MissingReleaseSDK", "请安装包含本机打包资源的游戏发行 SDK。");
		return false;
	}
	if (TimeoutMinutes < 1 || TimeoutMinutes > 1440 || FPaths::GetExtension(OutputFile) != TEXT("mod") ||
	    !IsCommandArgument(OutputFile) || !IsCommandArgument(Resources) ||
	    !IsCommandArgument(FullPath(FPaths::GetProjectFilePath())) || FPaths::FileExists(OutputFile) ||
	    FPaths::IsUnderDirectory(OutputFile, FullPath(FPaths::ProjectContentDir())) ||
	    FPaths::IsUnderDirectory(OutputFile, Resources))
	{
		OutError =
		    LOCTEXT("BadOutput",
		            "请使用有效的输出目录和超时设置。已有同名包不会覆盖，且输出不能放在 Mod 内容或基础发布目录内。");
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
	if (!IsCommandArgument(WorkDirectory))
	{
		return Fail(TEXT("Use a new private directory for each packaging request."));
	}
	const double Deadline = FPlatformTime::Seconds() + Request.TimeoutMinutes * 60.0;
	TArray<TSharedPtr<FJsonValue>> Sources;
	FString Failure;
	FModNativeSources Native;
	const FString SDK = SDKPluginDirectory();
	if (!PrepareModNativeSources(SDK, WorkDirectory, Native, Sources, Failure))
	{
		return Fail(Failure);
	}
	const auto Settings = ReadAuthorSettings();
	if (!Settings)
	{
		return Fail(TEXT("Missing published SDK settings."));
	}
	TArray<TSharedPtr<FJsonValue>> Implementations;
	TSharedRef<FJsonObject> Generated = MakeShared<FJsonObject>();
	if (!Native.Implementations.IsEmpty())
	{
		Generated = DeclareNativeContracts(Native, *Settings);
		if (!TakeWasmImplementations(*Generated, Implementations))
		{
			return Fail(TEXT("The SDK did not provide valid WASM implementation declarations."));
		}
	}
	const bool bHasWasm = !Implementations.IsEmpty();
	FProjectModStage ProjectStage;
	if (!StageProjectContent(WorkDirectory, bHasWasm, ProjectStage, Failure))
	{
		return Fail(Failure);
	}
	// The commandlet receives an independent snapshot after the Editor saved the project.
	const bool bHasContent = !ProjectStage.MigratedPackages.IsEmpty();
	TSharedPtr<FJsonObject> Extensions;
	if (!CollectModBlueprints(ProjectStage.MigratedPackages, Implementations, Failure))
	{
		return Fail(Failure);
	}
	if (!ReadExtensionManifest(Request.ExtensionsFile, ProjectStage, Extensions) ||
	    !MergeModContracts(*Generated, Implementations, Extensions) ||
	    (Extensions && !ValidateExtensionContracts(*Extensions, *Settings)))
	{
		return Fail(TEXT("Invalid extension manifest, SDK contract, or asset path."));
	}
	const auto Logical = MakeShared<FJsonObject>();
	Logical->SetStringField(TEXT("name"), Request.ProjectName);
	Logical->SetStringField(TEXT("version"), Request.ModVersion);
	Logical->SetArrayField(TEXT("implementations"), MoveTemp(Implementations));
	ModContent::FPortablePayload Payload;
	if (bHasContent)
	{
		if (!CompilePortableContent(ProjectStage, SDK, *Settings, Deadline, Payload, Failure))
		{
			return Fail(Failure);
		}
		// Hash the complete, frozen source section. A second directory scan could observe a different revision.
		if (!RecordPackageSource(Payload.Source, PackageWire::SourcePath, Sources))
		{
			return Fail(TEXT("Cannot record the migrated Mod content inventory."));
		}
		const auto Descriptor = MakeShared<FJsonObject>();
		Descriptor->SetNumberField(TEXT("version"), ModContent::ContentVersion);
		Descriptor->SetStringField(TEXT("contractSha256"), Payload.ContractDigest);
		Logical->SetObjectField(TEXT("portableContent"), Descriptor);
	}
	Logical->SetStringField(TEXT("format"), TEXT("UMF.ModPackage"));
	Logical->SetNumberField(TEXT("schemaVersion"),
	                        bHasContent ? PackageWire::WireVersion : PackageWire::LegacyWireVersion);
	Logical->SetStringField(TEXT("guid"), ProjectStage.Guid.ToString(EGuidFormats::DigitsLower));
	Logical->SetStringField(TEXT("packageRoot"), TEXT("/") + ProjectStage.PluginName + TEXT("/"));
	Logical->SetObjectField(TEXT("game"), MakeGameIdentity(*Settings));
	if (bHasWasm && !SetWasmProgram(*Settings, *Logical))
	{
		return Fail(TEXT("Missing or invalid wasm32 protocol in the published SDK."));
	}
	const FString SourceDigest = PackageSourceDigest(Sources);
	if (SourceDigest.IsEmpty())
	{
		return Fail(TEXT("Cannot hash the Mod source inventory."));
	}
	Logical->SetStringField(TEXT("sourceSha256"), SourceDigest);
	if (Extensions)
	{
		Logical->SetObjectField(TEXT("extensions"), Extensions);
	}
	FString WasmFile;
	if (bHasWasm && !CompileModWasm(Native, SDK, WorkDirectory, Deadline, WasmFile, Failure))
	{
		return Fail(Failure);
	}
	FModArchiveWriter Writer(Request.OutputFile, WorkDirectory);
	if (!Writer.Begin(Logical, WasmFile, Failure) || (bHasContent && !Writer.AddPortableContent(Payload, Failure)))
	{
		return Fail(Failure);
	}
	if (FPlatformTime::Seconds() >= Deadline)
	{
		return Fail(TEXT("Mod packaging timed out before publication."));
	}
	if (!Writer.Commit(OutResult, Failure))
	{
		return Fail(Failure);
	}
	OutResult->SetBoolField(TEXT("shippingValidated"), false);
	return true;
}
} // namespace Mod::Editor

#undef LOCTEXT_NAMESPACE
