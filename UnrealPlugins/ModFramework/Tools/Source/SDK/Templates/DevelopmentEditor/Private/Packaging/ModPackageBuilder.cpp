// Copyright (c) 2026 Nelaric Contributors
/** @file ModPackageBuilder.cpp
 * @brief Build a Mod from the saved author project and its SDK.
 */
#include "ModPackageBuilder.h"

#if UMF_WITH_PORTABLE_CONTENT
#include "ModContentCompiler/ModContentCompiler.h"
#endif
#include "ModPackageFormat.h"
#include "ModPackageImplementations.h"

#include "Algo/AnyOf.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Blueprint/BlueprintSupport.h"
#include "UObject/SoftObjectPath.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Interfaces/IPluginManager.h"
#include "Interfaces/IProjectManager.h"
#include "Internationalization/Regex.h"
#include "Misc/EngineVersion.h"
#include "Misc/Guid.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "ModArchiveWriter.h"
#include "ModAuthorServices.h"
#include "ModAuthoring.h"
#include "ModProjectCook.h"
#include "ModProjectPackage.h"
#include "ModSdkPackageData.h"
#include "Modules/ModuleManager.h"
#include "Serialization/JsonSerializer.h"
#include "Templates/Tuple.h"

#define LOCTEXT_NAMESPACE "ModPackageBuilder"

DEFINE_LOG_CATEGORY_STATIC(LogModPackaging, Log, All);

namespace Mod::Editor
{
namespace
{
using PackageWire::MaxManifestSize;

constexpr TCHAR InvalidExtensionInput[] = TEXT("Invalid extension manifest, SDK contract, or asset path.");

FString FullPath(const FString& Path)
{
	FString Result = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir(), Path);
	FPaths::NormalizeFilename(Result);
	FPaths::CollapseRelativeDirectories(Result);
	return Result;
}

FString ProjectExtensionsFile()
{
	const FString Path = FullPath(TEXT("Extensions.json"));
	return FPaths::FileExists(Path) ? Path : FString();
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

FString PackageSuffix(const FModCookTarget& Target)
{
	return FString::Printf(TEXT("-%s-%s"), Target.Platform, Target.Architecture);
}

FString NextModVersion(const FString& Directory, const FString& ProjectName, const FString& Suffix)
{
	const FString Prefix = ProjectName + TEXT("-");
	TArray<FString> ExistingPackages;
	IFileManager::Get().FindFiles(ExistingPackages, *(Directory / (Prefix + TEXT("*.mod"))), true, true);

	auto Latest = MakeTuple(1, 0, 0);
	bool bAdvance = false;
	for (const FString& File : ExistingPackages)
	{
		FString Version = FPaths::GetBaseFilename(File).RightChop(Prefix.Len());
		FString Variant;
		int32 Separator = INDEX_NONE;
		if (Version.FindChar(TEXT('-'), Separator))
		{
			Variant = Version.Mid(Separator);
			Version.LeftInline(Separator);
			if (!Algo::AnyOf(PackageWire::SupportedCookTargets,
			                 [&Variant](const FModCookTarget& Target) { return PackageSuffix(Target) == Variant; }))
			{
				continue;
			}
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
			// A new platform joins the latest release. Rebuilding it or a portable archive advances the version.
			bAdvance = (Existing == Latest && bAdvance) || Suffix.IsEmpty() || Variant.IsEmpty() || Variant == Suffix;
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

// Only the game developer can select this mode when building the SDK.
constexpr bool bPortableSDK = UMF_WITH_PORTABLE_CONTENT != 0;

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

TSharedPtr<FJsonObject> MakeCookTarget(const FJsonObject& Settings, const FModCookTarget& Target)
{
	const auto& Game = *Settings.GetObjectField(TEXT("gameProject"));
	const TSharedPtr<FJsonObject>* Backends = nullptr;
	FString Backend = TEXT("IoStore");
	if (Game.HasField(TEXT("modBackends")) && (!Game.TryGetObjectField(TEXT("modBackends"), Backends) || !*Backends ||
	                                           !PackageWire::ReadToken(**Backends, Target.Platform, Backend) ||
	                                           (!Backend.Equals(TEXT("IoStore"), ESearchCase::CaseSensitive) &&
	                                            !Backend.Equals(TEXT("Pak"), ESearchCase::CaseSensitive))))
	{
		return {};
	}
	const auto Descriptor = MakeShared<FJsonObject>();
	Descriptor->SetStringField(TEXT("platform"), Target.Platform);
	Descriptor->SetStringField(TEXT("architecture"), Target.Architecture);
	Descriptor->SetStringField(TEXT("cookPlatform"), Target.CookPlatform);
	Descriptor->SetStringField(TEXT("engineVersion"), FEngineVersion::Current().ToString(EVersionComponent::Patch));
	Descriptor->SetStringField(TEXT("backend"), Backend);
	return Descriptor;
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

/// Retain the selected JSON field until AssetTools assigns the destination package name.
struct FExtensionAsset
{
	TSharedPtr<FJsonObject> Entry;
	const TCHAR* Key;
	FString Path;
};

bool CollectExtensionAsset(const TSharedPtr<FJsonObject>& Object, bool bPatch, TArray<FExtensionAsset>& Assets)
{
	const FJsonObject& Entry = *Object;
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
	if (!Entry.TryGetStringField(Key, Path) || (bClassPath && !Path.EndsWith(TEXT("_C"))))
	{
		return false;
	}
	Assets.Add({Object, Key, MoveTemp(Path)});
	return true;
}

bool ReadExtensionManifest(const FString& Filename, const FGuid& Self, TSharedPtr<FJsonObject>& Extensions,
                           TArray<FExtensionAsset>& Assets)
{
	if (Filename.IsEmpty())
	{
		return true;
	}
	double Version = 0;
	TUniquePtr<FArchive> File(IFileManager::Get().CreateFileReader(*Filename));
	if (!File || File->TotalSize() <= 0 || File->TotalSize() > MaxManifestSize ||
	    !ReadJson(*File, File->TotalSize(), Extensions) ||
	    !Extensions->TryGetNumberField(TEXT("schemaVersion"), Version) || Version != 3)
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
			if ((bReference || bService) && !NormalizeModReference(**Entry, Self, bService, References))
			{
				UE_LOG(LogModPackaging, Error,
				       TEXT("Expected a distinct Mod GUID for a dependency, conflict or service provider."));
				return false;
			}
			if ((bContent || bPatch) && !CollectExtensionAsset(*Entry, bPatch, Assets))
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

bool WriteAssetReferences(const FAssetReferences& References, const FProjectModStage& Stage, FJsonObject& Manifest,
                          FString& Error)
{
	if (References.Entries.IsEmpty())
	{
		return true;
	}
	TArray<TSharedPtr<FJsonValue>> Entries;
	auto& Registry = IAssetRegistry::GetChecked();
	for (const auto& Ref : References.Entries)
	{
		FString Target = Ref.Source;
		if (Ref.bClass)
		{
			const FAssetData Asset = Registry.GetAssetByObjectPath(FSoftObjectPath(Ref.Source), true, false);
			FString Generated;
			if (!Asset.GetTagValue(FBlueprintTags::GeneratedClassPath, Generated))
			{
				Error = TEXT("Expected a Blueprint class reference: ") + Ref.Source;
				return false;
			}
			Target = FPackageName::ExportTextPathToObjectPath(Generated);
		}
		if (!Stage.RemapObjectPath(Target))
		{
			Error = TEXT("Missing migrated script asset: ") + Ref.Source;
			return false;
		}
		const auto Item = MakeShared<FJsonObject>();
		Item->SetStringField(TEXT("source"), Ref.Source);
		Item->SetStringField(TEXT("path"), Target);
		Item->SetStringField(TEXT("owner"), Ref.Owner);
		Item->SetStringField(TEXT("type"), Ref.Type);
		Item->SetBoolField(TEXT("class"), Ref.bClass);
		Item->SetBoolField(TEXT("soft"), Ref.bSoft);
		Entries.Add(MakeShared<FJsonValueObject>(Item));
	}
	const auto Table = MakeShared<FJsonObject>();
	Table->SetNumberField(TEXT("version"), 1);
	Table->SetArrayField(TEXT("entries"), MoveTemp(Entries));
	Manifest.SetObjectField(TEXT("assetReferences"), Table);
	return true;
}

bool ReadModInputs(const FString& Filename, const FGuid& Self, TSharedPtr<FJsonObject>& Extensions,
                   TArray<FExtensionAsset>& Assets, TSet<FName>& Roots, FString& Error)
{
	if (!ReadExtensionManifest(Filename, Self, Extensions, Assets))
	{
		Error = InvalidExtensionInput;
		return false;
	}
	IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	Registry.ScanPathsSynchronous({TEXT("/Game")});
	Registry.WaitForCompletion();
	if (!FindModBlueprintRoots(Registry, Roots))
	{
		Error = TEXT("Cannot enumerate saved Mod Blueprints.");
		return false;
	}
	return true;
}
} // namespace

bool ReadAuthorCatalog(Env::FGameCatalog& Out, FString& Error)
{
	const auto Settings = ReadAuthorSettings();
	const TSharedPtr<FJsonObject>* Catalog = nullptr;
	if (!Settings || !Settings->TryGetObjectField(TEXT("catalog"), Catalog) || !*Catalog)
	{
		Error = TEXT("Missing compiled SDK operation catalog.");
		return false;
	}
	return Env::Contract::ReadCatalog(**Catalog, Out, Error);
}

bool FModPackageRequest::GetCookTargetRequirement(bool& bRequired, FText& OutError)
{
	bRequired = false;
	if (bPortableSDK)
	{
		return true;
	}
	// The picker only needs to know whether any root exists. Leave GUID creation and
	// the dependency walk to the commandlet so cancelling the picker has no side effects.
	TSharedPtr<FJsonObject> Extensions;
	TArray<FExtensionAsset> Assets;
	TSet<FName> Roots;
	FString Error;
	if (!ReadModInputs(ProjectExtensionsFile(), FGuid(), Extensions, Assets, Roots, Error))
	{
		OutError = FText::FromString(Error);
		return false;
	}
	bRequired = !Roots.IsEmpty() || !Assets.IsEmpty();
	if (!bRequired)
	{
		const FString SDK = SDKPluginDirectory();
		FAssetReferences References;
		if (!FModAuthoring::Preview(SDK, [&](const FString&, IModAuthoring& Tool)
		                            { return Tool.CollectAssetReferences(SDK, References, Error); }))
		{
			OutError = FText::FromString(Error);
			return false;
		}
		bRequired = !References.Entries.IsEmpty();
	}
	return true;
}

TSharedRef<FJsonObject> FModPackageRequest::ToJson() const
{
	const auto Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("format"), TEXT("UMF.ModPackageBuildRequest"));
	Json->SetNumberField(TEXT("schemaVersion"), 0);
	Json->SetBoolField(TEXT("packageProject"), true);
	Json->SetStringField(TEXT("pluginName"), ProjectName);
	Json->SetStringField(TEXT("modVersion"), ModVersion);
	Json->SetStringField(TEXT("cookTarget"), CookTarget ? CookTarget->Name() : FString());
	Json->SetStringField(TEXT("extensionsFile"), ExtensionsFile);
	Json->SetStringField(TEXT("outputFile"), OutputFile);
	Json->SetNumberField(TEXT("timeoutMinutes"), TimeoutMinutes);
	return Json;
}

bool FModPackageRequest::ForProject(const FModCookTarget* Target, FModPackageRequest& OutRequest, FText& OutError)
{
	OutRequest = FModPackageRequest{};
	OutRequest.ProjectName = FPaths::GetBaseFilename(FPaths::GetProjectFilePath());
	OutRequest.ExtensionsFile = ProjectExtensionsFile();
	const FString Directory = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("PackagedMods"));
	OutRequest.CookTarget = bPortableSDK ? nullptr : Target;
	const FString Suffix = OutRequest.CookTarget ? PackageSuffix(*OutRequest.CookTarget) : FString();
	OutRequest.ModVersion = NextModVersion(Directory, OutRequest.ProjectName, Suffix);
	if (OutRequest.ModVersion.IsEmpty())
	{
		OutError = LOCTEXT("VersionExhausted", "No higher Mod version is available for this project.");
		return false;
	}
	OutRequest.OutputFile =
	    Directory / (OutRequest.ProjectName + TEXT("-") + OutRequest.ModVersion + Suffix + TEXT(".mod"));
	return OutRequest.Validate(OutError);
}

bool FModPackageRequest::Read(const FString& File, FModPackageRequest& OutRequest, FText& OutError)
{
	TSharedPtr<FJsonObject> Json;
	FString Format, TargetName;
	double Schema = 0, Timeout = 0;
	bool bPackageProject = false;
	TUniquePtr<FArchive> Input(IFileManager::Get().CreateFileReader(*File));
	if (!Input || Input->TotalSize() <= 0 || Input->TotalSize() > MaxManifestSize ||
	    !ReadJson(*Input, Input->TotalSize(), Json) || Json->Values.Num() != 9 ||
	    !Json->TryGetStringField(TEXT("format"), Format) || Format != TEXT("UMF.ModPackageBuildRequest") ||
	    !Json->TryGetNumberField(TEXT("schemaVersion"), Schema) || Schema != 0 ||
	    !Json->TryGetBoolField(TEXT("packageProject"), bPackageProject) ||
	    !Json->TryGetStringField(TEXT("pluginName"), OutRequest.ProjectName) ||
	    !Json->TryGetStringField(TEXT("modVersion"), OutRequest.ModVersion) ||
	    !Json->HasTypedField<EJson::String>(TEXT("cookTarget")) ||
	    !Json->TryGetStringField(TEXT("cookTarget"), TargetName) ||
	    !Json->TryGetStringField(TEXT("extensionsFile"), OutRequest.ExtensionsFile) ||
	    !Json->TryGetStringField(TEXT("outputFile"), OutRequest.OutputFile) ||
	    !Json->TryGetNumberField(TEXT("timeoutMinutes"), Timeout) || !FMath::IsFinite(Timeout) || Timeout < 1 ||
	    Timeout > 1440 || Timeout != static_cast<int32>(Timeout))
	{
		OutError =
		    LOCTEXT("InvalidRequest", "Provide a complete Mod packaging request with a single string for cookTarget.");
		return false;
	}
	if (!bPackageProject)
	{
		OutError = LOCTEXT("ProjectRequired", "Open the standalone Mod project to package it.");
		return false;
	}
	OutRequest.CookTarget = nullptr;
	if (!TargetName.IsEmpty())
	{
		for (const FModCookTarget& Target : PackageWire::SupportedCookTargets)
		{
			if (TargetName.Equals(Target.Name(), ESearchCase::CaseSensitive))
			{
				OutRequest.CookTarget = &Target;
				break;
			}
		}
		if (!OutRequest.CookTarget)
		{
			OutError =
			    FText::Format(LOCTEXT("BadTarget", "Unsupported Mod asset target {0}."), FText::FromString(TargetName));
			return false;
		}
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
	if (bPortableSDK && CookTarget)
	{
		OutError = LOCTEXT("UnexpectedCookTarget", "Leave cookTarget empty when packaging with a cross-platform SDK.");
		return false;
	}
	if (!Matches(ProjectName, TEXT("[A-Za-z][A-Za-z0-9_]{0,63}")))
	{
		OutError = LOCTEXT("BadName", "The Mod project name must start with a letter and contain at most 64 ASCII "
		                              "letters, digits or underscores.");
		return false;
	}
	if (!IProjectManager::Get().GetCurrentProject() || IPluginManager::Get().FindPlugin(ProjectName) ||
	    ProjectName != FPaths::GetBaseFilename(FPaths::GetProjectFilePath()))
	{
		OutError = LOCTEXT("BadProject", "Open the project to package. Its name must have a dedicated package root.");
		return false;
	}
	if (!Matches(ModVersion, TEXT("(0|[1-9][0-9]*)\\.(0|[1-9][0-9]*)\\.(0|[1-9][0-9]*)")) || ModVersion.Len() > 64)
	{
		OutError = LOCTEXT("BadVersion", "Enter a three-part Mod version, such as 1.0.0.");
		return false;
	}
	const FString SDK = SDKPluginDirectory();
	const FString Resources = SDK / TEXT("Resources");
	if (!PLATFORM_WINDOWS && !PLATFORM_MAC && !PLATFORM_LINUX)
	{
		OutError =
		    LOCTEXT("UnsupportedHost", "Package the Mod on Windows, macOS or Linux with the corresponding game SDK.");
		return false;
	}
	if (SDK.IsEmpty() || !ReadAuthorSettings().IsValid())
	{
		OutError = LOCTEXT("MissingReleaseSDK", "Install a game release SDK with packaging resources for this host.");
		return false;
	}
	if (TimeoutMinutes < 1 || TimeoutMinutes > 1440 || FPaths::GetExtension(OutputFile) != TEXT("mod") ||
	    !IsCommandArgument(OutputFile) || !IsCommandArgument(Resources) ||
	    !IsCommandArgument(FullPath(FPaths::GetProjectFilePath())) || FPaths::FileExists(OutputFile) ||
	    FPaths::IsUnderDirectory(OutputFile, FullPath(FPaths::ProjectContentDir())) ||
	    FPaths::IsUnderDirectory(OutputFile, Resources))
	{
		OutError = LOCTEXT(
		    "BadOutput",
		    "Choose a valid timeout and an unused output path outside the Mod content and base release folders.");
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
	FProjectModStage ProjectStage;
	if (!ResolveProjectGuid(ProjectStage.Guid, Failure))
	{
		return Fail(Failure);
	}
	FAuthorServices Services;
	Services.ModId = ProjectStage.Guid.ToString(EGuidFormats::DigitsLower);
	if (!Services.Discover(Failure))
	{
		return Fail(Failure);
	}
	const FString SDK = SDKPluginDirectory();
	const auto Settings = ReadAuthorSettings();
	if (!Settings)
	{
		return Fail(TEXT("Missing published SDK settings."));
	}
	TArray<TSharedPtr<FJsonValue>> Implementations;
	FModAuthoring Adapters({SDK, WorkDirectory, Deadline, *Settings, Services, Sources, {}, {}, {}});
	const FModCookTarget* CookTarget = Request.CookTarget;
	bool bHasPrograms = false;
	FAssetReferences References;
	TSharedPtr<FJsonObject> Extensions;
	TArray<FExtensionAsset> Assets;
	TSet<FName> Roots;
	if (!Adapters.Collect(bHasPrograms, Failure) || !Adapters.CollectAssetReferences(References, Failure) ||
	    !ReadModInputs(Request.ExtensionsFile, ProjectStage.Guid, Extensions, Assets, Roots, Failure))
	{
		return Fail(Failure);
	}
	ProjectStage.PluginName = TEXT("Mod_") + Services.ModId;
	References.AppendRoots(Roots);
	for (FExtensionAsset& Asset : Assets)
	{
		if (!ProjectStage.ResolveSourcePath(Asset.Path))
		{
			return Fail(InvalidExtensionInput);
		}
		Roots.Add(FName(*FPackageName::ObjectPathToPackageName(Asset.Path)));
	}
	if (!StageProjectContent(WorkDirectory, MoveTemp(Roots), bHasPrograms, bPortableSDK, ProjectStage, Failure))
	{
		return Fail(Failure);
	}
	// The commandlet receives an independent snapshot after the Editor saved the project.
	const bool bHasContent = !ProjectStage.MigratedPackages.IsEmpty();
	if (!bPortableSDK && bHasContent != (CookTarget != nullptr))
	{
		return Fail(bHasContent ? TEXT("A Mod with assets requires one cookTarget.")
		                        : TEXT("A program-only Mod requires an empty cookTarget."));
	}
	if (bHasContent && bPortableSDK &&
	    (!Settings->HasTypedField<EJson::String>(TEXT("hostContentDigest")) ||
	     !Settings->HasTypedField<EJson::String>(TEXT("hostContentSha256"))))
	{
		return Fail(TEXT("Cross-platform Mod loading requires an SDK with the host content contract."));
	}
#if UMF_WITH_PORTABLE_CONTENT
	FPortableSourceMount Snapshot;
	if (bHasContent && !Snapshot.Open(ProjectStage, Failure))
	{
		return Fail(Failure);
	}
#endif
	for (FExtensionAsset& Asset : Assets)
	{
		if (!ProjectStage.RemapObjectPath(Asset.Path))
		{
			return Fail(InvalidExtensionInput);
		}
		Asset.Entry->SetStringField(Asset.Key, Asset.Path);
	}
	if (!Adapters.Bind(ProjectStage.MigratedPackages, Implementations, Extensions, Failure) ||
	    (Extensions && !ValidateExtensionContracts(*Extensions, *Settings)))
	{
		return Fail(Failure.IsEmpty() ? InvalidExtensionInput : Failure);
	}
	// Publish declarations before resolving imports. Mutually dependent authors can exchange contracts
	// before either side has produced a complete executable.
	const FString ServiceFile = FPaths::GetPath(Request.OutputFile) / (Request.ProjectName + TEXT(".modservice"));
	if ((Extensions && !Services.CollectObjectOffers(*Extensions, Failure)) ||
	    !Services.WriteDeclarations(ServiceFile, Failure) || !Services.Merge(Request.ModVersion, Extensions, Failure))
	{
		return Fail(Failure);
	}
	const auto Logical = MakeShared<FJsonObject>();
	if (!WriteAssetReferences(References, ProjectStage, *Logical, Failure))
	{
		return Fail(Failure);
	}
	Logical->SetStringField(TEXT("name"), Request.ProjectName);
	Logical->SetStringField(TEXT("version"), Request.ModVersion);
	Logical->SetArrayField(TEXT("implementations"), MoveTemp(Implementations));
	FString Project;
	TSharedPtr<FJsonObject> Cook;
#if UMF_WITH_PORTABLE_CONTENT
	ModContent::FPortablePayload Payload;
#endif
	if (CookTarget)
	{
		Cook = MakeCookTarget(*Settings, *CookTarget);
		if (!Cook)
		{
			return Fail(TEXT("No valid SDK content backend for ") + CookTarget->Name());
		}
		Logical->SetObjectField(TEXT("target"), Cook);
		if (!PrepareModCookProject(WorkDirectory, ProjectStage.PluginName, SDK, Project))
		{
			return Fail(TEXT("Could not prepare the current Mod project for the cooker."));
		}
		TArray<FString> StagedFiles;
		IFileManager::Get().FindFilesRecursive(StagedFiles, *ProjectStage.ContentDirectory, TEXT("*"), true, false);
		for (const FString& File : StagedFiles)
		{
			FString Relative = File;
			if (!FPaths::MakePathRelativeTo(Relative, *(ProjectStage.ContentDirectory + TEXT("/"))) ||
			    !RecordPackageSource(File, TEXT("Content/") + Relative, Sources))
			{
				return Fail(TEXT("Could not record the migrated asset ") + File);
			}
		}
	}
#if UMF_WITH_PORTABLE_CONTENT
	else if (bHasContent)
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
#endif
	Logical->SetStringField(TEXT("format"), TEXT("UMF.ModPackage"));
	Logical->SetNumberField(TEXT("schemaVersion"), PackageWire::WireVersion);
	Logical->SetStringField(TEXT("guid"), ProjectStage.Guid.ToString(EGuidFormats::DigitsLower));
	Logical->SetStringField(TEXT("packageRoot"), TEXT("/") + ProjectStage.PluginName + TEXT("/"));
	Logical->SetObjectField(TEXT("game"), MakeGameIdentity(*Settings));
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
	TArray<FProgramOutput> Programs;
	if (!Adapters.Compile(Programs, Failure))
	{
		return Fail(Failure);
	}
	FModArchiveWriter Writer(Request.OutputFile, WorkDirectory);
	if (!Writer.Begin(Logical, Programs, Failure))
	{
		return Fail(Failure);
	}
	if (CookTarget)
	{
		const auto& Target = *CookTarget;
		UE_LOG(LogModPackaging, Display, TEXT("Packaging %s for %s."), *Request.ProjectName, *Target.Name());
		FString Stage;
		const bool bIoStore = Cook->GetStringField(TEXT("backend")) == TEXT("IoStore");
		if (!CookModTarget(Project, ProjectStage.PluginName, Target, bIoStore, WorkDirectory / TEXT("Cook"), Deadline,
		                   Stage))
		{
			return Fail(TEXT("Cook or container creation failed for ") + Target.Name() + TEXT(". See the Unreal log."));
		}
		if (!Writer.AddContent(Stage, Request.ProjectName, ProjectStage.PluginName, Failure))
		{
			return Fail(Failure);
		}
	}
#if UMF_WITH_PORTABLE_CONTENT
	else if (bHasContent && !Writer.AddPortableContent(Payload, Failure))
	{
		return Fail(Failure);
	}
#endif
	if (FPlatformTime::Seconds() >= Deadline)
	{
		return Fail(TEXT("Mod packaging timed out before publication."));
	}
	if (!Writer.Commit(OutResult, Failure))
	{
		return Fail(Failure);
	}
	if (!Services.Exports.IsEmpty())
	{
		OutResult->SetStringField(TEXT("serviceDeclarations"), ServiceFile);
	}
	OutResult->SetBoolField(TEXT("shippingValidated"), false);
	return true;
}
} // namespace Mod::Editor

#undef LOCTEXT_NAMESPACE
