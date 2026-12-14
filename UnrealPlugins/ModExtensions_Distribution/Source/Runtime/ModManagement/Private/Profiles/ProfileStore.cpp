// Copyright (c) 2026 Nelaric Contributors
/** @file ProfileStore.cpp
 * @brief Persists ModManagement preferences and reads portable manifests.
 */
#include "ProfileStore.h"

#include "Containers/StringConv.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace Mod::Management::Profiles
{
namespace
{
constexpr int32 MaxDocumentBytes = 4 * 1024 * 1024;
constexpr int32 MaxProfiles = 128;
constexpr int32 MaxPreferences = 4096;
constexpr int32 MaxPackItems = 128;
constexpr TCHAR DefaultName[] = TEXT("Default");
constexpr TCHAR ProfileFormat[] = TEXT("UMF.ModProfile");
constexpr TCHAR PackFormat[] = TEXT("UMF.ModPack");
constexpr TCHAR StoreFormat[] = TEXT("UMF.ModProfiles");

FString StorePath()
{
	return FPaths::ProjectSavedDir() / TEXT("ModManagement") / TEXT("Profiles.json");
}

bool IsLabel(const FString& Name)
{
	if (Name.IsEmpty() || Name.Len() > 64 || Name.TrimStartAndEnd() != Name)
	{
		return false;
	}
	for (TCHAR Character : Name)
	{
		if (Character < 0x20 || (Character >= 0x7f && Character <= 0x9f))
		{
			return false;
		}
	}
	return true;
}

bool IsVersion(const FString& Version)
{
	TArray<FString> Parts;
	if (Version.Len() > 64 || Version.ParseIntoArray(Parts, TEXT("."), false) != 3)
	{
		return false;
	}
	for (const FString& Part : Parts)
	{
		if (Part.IsEmpty() || (Part.Len() > 1 && Part[0] == '0'))
		{
			return false;
		}
		for (TCHAR Character : Part)
		{
			if (Character < '0' || Character > '9')
			{
				return false;
			}
		}
	}
	return true;
}

TSharedRef<FJsonObject> Document(const TCHAR* Format)
{
	const auto Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("format"), Format);
	Root->SetNumberField(TEXT("schemaVersion"), 1);
	return Root;
}

bool ParseDocument(const FString& Json, const TCHAR* Format, TSharedPtr<FJsonObject>& Root)
{
	FString Actual;
	double Schema = 0;
	return Json.Len() <= MaxDocumentBytes && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) &&
	       Root && Root->TryGetStringField(TEXT("format"), Actual) &&
	       Actual.Equals(Format, ESearchCase::CaseSensitive) &&
	       Root->HasTypedField<EJson::Number>(TEXT("schemaVersion")) &&
	       Root->TryGetNumberField(TEXT("schemaVersion"), Schema) && Schema == 1;
}

FModManagementResult Serialize(const TSharedRef<FJsonObject>& Root, FString& OutJson)
{
	OutJson.Reset();
	if (!FJsonSerializer::Serialize(Root, TJsonWriterFactory<>::Create(&OutJson)) ||
	    FTCHARToUTF8(*OutJson).Length() > MaxDocumentBytes)
	{
		OutJson.Reset();
		return {EModManagementStatus::StorageError, TEXT("Cannot serialize the document within the size limit.")};
	}
	return {};
}

TSharedRef<FJsonObject> ProfileObject(const FModProfile& Profile)
{
	auto Root = Document(ProfileFormat);
	Root->SetStringField(TEXT("name"), Profile.Name);
	Root->SetBoolField(TEXT("enableByDefault"), Profile.bEnableByDefault);
	TArray<TSharedPtr<FJsonValue>> Items;
	for (const FModProfileEntry& Entry : Profile.Mods)
	{
		auto Item = MakeShared<FJsonObject>();
		Item->SetStringField(TEXT("guid"), Entry.Guid.ToString(EGuidFormats::Digits).ToLower());
		Item->SetBoolField(TEXT("enabled"), Entry.bEnabled);
		Item->SetStringField(TEXT("version"), Entry.PinnedVersion);
		if (Entry.Order != INDEX_NONE)
		{
			Item->SetNumberField(TEXT("order"), Entry.Order);
		}
		if (!Entry.Settings.IsEmpty())
		{
			Item->SetStringField(TEXT("settings"), Entry.Settings);
		}
		Items.Add(MakeShared<FJsonValueObject>(Item));
	}
	Root->SetArrayField(TEXT("mods"), MoveTemp(Items));
	return Root;
}

bool ReadIdentity(const FJsonObject& Item, TSet<FGuid>& Seen, FGuid& Guid, FString& Version)
{
	FString Id;
	if (!Item.HasTypedField<EJson::String>(TEXT("guid")) || !Item.TryGetStringField(TEXT("guid"), Id) ||
	    !FGuid::ParseExact(Id, EGuidFormats::Digits, Guid) || !Guid.IsValid() || Seen.Contains(Guid) ||
	    !Item.HasTypedField<EJson::String>(TEXT("version")) || !Item.TryGetStringField(TEXT("version"), Version) ||
	    (!Version.IsEmpty() && !IsVersion(Version)))
	{
		return false;
	}
	Seen.Add(Guid);
	return true;
}

bool ReadProfile(const FJsonObject& Root, FModProfile& Profile)
{
	const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
	if (!Root.HasTypedField<EJson::String>(TEXT("name")) || !Root.TryGetStringField(TEXT("name"), Profile.Name) ||
	    !IsLabel(Profile.Name) || !Root.HasTypedField<EJson::Boolean>(TEXT("enableByDefault")) ||
	    !Root.TryGetBoolField(TEXT("enableByDefault"), Profile.bEnableByDefault) ||
	    !Root.TryGetArrayField(TEXT("mods"), Items) || Items->Num() > MaxPreferences)
	{
		return false;
	}
	TSet<FGuid> Seen;
	for (const auto& Value : *Items)
	{
		const TSharedPtr<FJsonObject>* Item = nullptr;
		FModProfileEntry& Entry = Profile.Mods.AddDefaulted_GetRef();
		if (!Value || !Value->TryGetObject(Item) || !Item->IsValid() ||
		    !ReadIdentity(**Item, Seen, Entry.Guid, Entry.PinnedVersion) ||
		    !(*Item)->HasTypedField<EJson::Boolean>(TEXT("enabled")) ||
		    !(*Item)->TryGetBoolField(TEXT("enabled"), Entry.bEnabled) ||
		    ((*Item)->HasField(TEXT("order")) && (!(*Item)->TryGetNumberField(TEXT("order"), Entry.Order) ||
		                                          Entry.Order < 0 || Entry.Order >= MaxPackItems)) ||
		    ((*Item)->HasField(TEXT("settings")) &&
		     (!(*Item)->TryGetStringField(TEXT("settings"), Entry.Settings) || Entry.Settings.Len() > 65536)))
		{
			return false;
		}
	}
	return true;
}

bool ReadStore(const FString& Path, FStore& Out)
{
	FString Json;
	TSharedPtr<FJsonObject> Root;
	const TArray<TSharedPtr<FJsonValue>>* Profiles = nullptr;
	if (IFileManager::Get().FileSize(*Path) > MaxDocumentBytes || !FFileHelper::LoadFileToString(Json, *Path) ||
	    !ParseDocument(Json, StoreFormat, Root) || !Root->TryGetStringField(TEXT("active"), Out.ActiveName) ||
	    !Root->TryGetArrayField(TEXT("profiles"), Profiles) || Profiles->Num() > MaxProfiles)
	{
		return false;
	}
	for (const auto& Value : *Profiles)
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		FModProfile Profile;
		FString Format;
		double Schema = 0;
		if (!Value || !Value->TryGetObject(Object) || !Object->IsValid() ||
		    !(*Object)->TryGetStringField(TEXT("format"), Format) || Format != ProfileFormat ||
		    !(*Object)->TryGetNumberField(TEXT("schemaVersion"), Schema) || Schema != 1 ||
		    !ReadProfile(**Object, Profile) || Out.Find(Profile.Name) != INDEX_NONE)
		{
			return false;
		}
		Out.Profiles.Add(MoveTemp(Profile));
	}
	return Out.Find(DefaultName) != INDEX_NONE && Out.Find(Out.ActiveName) != INDEX_NONE;
}

FStore LoadStore()
{
	FStore Loaded;
	const FString Path = StorePath();
	if (IFileManager::Get().FileExists(*Path))
	{
		if (ReadStore(Path, Loaded))
		{
			return Loaded;
		}
		// A damaged opt-out list must never enable previously disabled code.
		Loaded = FStore();
		Loaded.ReadError = TEXT("Cannot read mod preferences at ") + Path;
	}
	Loaded.ActiveName = DefaultName;
	FModProfile& Profile = Loaded.Profiles.AddDefaulted_GetRef();
	Profile.Name = DefaultName;
	Profile.bEnableByDefault = Loaded.ReadError.IsEmpty();
	return Loaded;
}
} // namespace

FStore& Store()
{
	static FStore Preferences = LoadStore();
	return Preferences;
}

int32 FStore::Find(const FString& Name) const
{
	return Profiles.IndexOfByPredicate([&Name](const FModProfile& Profile) { return Profile.Name == Name; });
}

int32 FStore::ActiveIndex() const
{
	return Find(Distribution::GetSettings().bEnableProfiles ? ActiveName : FString(DefaultName));
}

FModManagementResult FStore::Add(FModProfile Profile)
{
	if (!IsLabel(Profile.Name) || Profiles.Num() >= MaxProfiles)
	{
		return {EModManagementStatus::InvalidInput, TEXT("Invalid profile name or profile limit reached.")};
	}
	if (Find(Profile.Name) != INDEX_NONE)
	{
		return {EModManagementStatus::Conflict, TEXT("Profile already exists: ") + Profile.Name};
	}
	Profiles.Add(MoveTemp(Profile));
	return {};
}

const FModProfileEntry* FindEntry(const FModProfile& Profile, FGuid Guid)
{
	return Profile.Mods.FindByPredicate([Guid](const FModProfileEntry& Entry) { return Entry.Guid == Guid; });
}

FModProfileEntry& EditEntry(FModProfile& Profile, FGuid Guid)
{
	if (FModProfileEntry* Entry =
	        Profile.Mods.FindByPredicate([Guid](const FModProfileEntry& Item) { return Item.Guid == Guid; }))
	{
		return *Entry;
	}
	FModProfileEntry& Entry = Profile.Mods.AddDefaulted_GetRef();
	Entry.Guid = Guid;
	Entry.bEnabled = Profile.bEnableByDefault;
	return Entry;
}

FModManagementResult WriteStore(const FStore& Updated)
{
	if (!Updated.ReadError.IsEmpty())
	{
		return {EModManagementStatus::StorageError, Updated.ReadError};
	}
	const auto Root = Document(StoreFormat);
	Root->SetStringField(TEXT("active"), Updated.ActiveName);
	TArray<TSharedPtr<FJsonValue>> Profiles;
	for (const FModProfile& Profile : Updated.Profiles)
	{
		if (Profile.Mods.Num() > MaxPreferences)
		{
			return {EModManagementStatus::StorageError, TEXT("The profile has too many mod preferences.")};
		}
		Profiles.Add(MakeShared<FJsonValueObject>(ProfileObject(Profile)));
	}
	Root->SetArrayField(TEXT("profiles"), MoveTemp(Profiles));
	FString Json;
	const auto Result = Serialize(Root, Json);
	if (Result.Status != EModManagementStatus::Success)
	{
		return Result;
	}

	const FString Path = StorePath();
	const FString Temp = Path + TEXT(".tmp");
	IFileManager& Files = IFileManager::Get();
	if (!Files.MakeDirectory(*FPaths::GetPath(Path), true) ||
	    !FFileHelper::SaveStringToFile(Json, *Temp, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) ||
	    !Files.Move(*Path, *Temp, true))
	{
		Files.Delete(*Temp);
		return {EModManagementStatus::StorageError, TEXT("Cannot save mod preferences at ") + Path};
	}
	return {};
}

FModManagementResult EncodeProfile(const FModProfile& Profile, FString& OutJson)
{
	return Serialize(ProfileObject(Profile), OutJson);
}

FModManagementResult DecodeProfile(const FString& Json, FModProfile& OutProfile)
{
	TSharedPtr<FJsonObject> Root;
	FModProfile Profile;
	if (!ParseDocument(Json, ProfileFormat, Root) || !ReadProfile(*Root, Profile))
	{
		return {EModManagementStatus::InvalidInput, TEXT("Invalid mod profile document.")};
	}
	OutProfile = MoveTemp(Profile);
	return {};
}

FModManagementResult EncodePack(const FString& Name, const TArray<FModInstallation>& Selected, FString& OutJson)
{
	const auto Root = Document(PackFormat);
	Root->SetStringField(TEXT("name"), Name);
	TArray<TSharedPtr<FJsonValue>> Items;
	for (const auto& Mod : Selected)
	{
		if (!Mod.Guid.IsValid())
		{
			continue;
		}
		auto Item = MakeShared<FJsonObject>();
		Item->SetStringField(TEXT("guid"), Mod.Guid.ToString(EGuidFormats::Digits).ToLower());
		Item->SetStringField(TEXT("version"), Mod.Version);
		if (!Mod.Provider.IsNone())
		{
			Item->SetStringField(TEXT("provider"), Mod.Provider.ToString());
			Item->SetStringField(TEXT("itemId"), Mod.ItemId);
		}
		Items.Add(MakeShared<FJsonValueObject>(Item));
	}
	Root->SetArrayField(TEXT("mods"), MoveTemp(Items));
	return Serialize(Root, OutJson);
}

FModManagementResult DecodePack(const FString& Json, const TArray<FModInstallation>& Installed, FModProfile& OutProfile,
                                TArray<FModPackItem>& OutMissing)
{
	OutMissing.Reset();
	TSharedPtr<FJsonObject> Root;
	FModProfile Profile;
	const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
	if (!ParseDocument(Json, PackFormat, Root) || !Root->HasTypedField<EJson::String>(TEXT("name")) ||
	    !Root->TryGetStringField(TEXT("name"), Profile.Name) || !IsLabel(Profile.Name) ||
	    !Root->TryGetArrayField(TEXT("mods"), Items) || Items->Num() > MaxPackItems)
	{
		return {EModManagementStatus::InvalidInput, TEXT("Invalid mod pack document.")};
	}
	TSet<FGuid> Seen;
	TArray<FModPackItem> Missing;
	for (const auto& Value : *Items)
	{
		const TSharedPtr<FJsonObject>* Item = nullptr;
		FModPackItem Release;
		if (!Value || !Value->TryGetObject(Item) || !Item->IsValid() ||
		    !ReadIdentity(**Item, Seen, Release.Guid, Release.Version) || Release.Version.IsEmpty())
		{
			return {EModManagementStatus::InvalidInput, TEXT("Invalid or duplicate mod pack release.")};
		}
		if ((*Item)->HasField(TEXT("provider")) || (*Item)->HasField(TEXT("itemId")))
		{
			FString Provider;
			if (!(*Item)->HasTypedField<EJson::String>(TEXT("provider")) ||
			    !(*Item)->TryGetStringField(TEXT("provider"), Provider) || !IsLabel(Provider) ||
			    !(*Item)->HasTypedField<EJson::String>(TEXT("itemId")) ||
			    !(*Item)->TryGetStringField(TEXT("itemId"), Release.ItemId) || Release.ItemId.Len() > 1024)
			{
				return {EModManagementStatus::InvalidInput, TEXT("Invalid mod pack acquisition hint.")};
			}
			Release.Provider = FName(*Provider);
		}
		Profile.Mods.Add({Release.Guid, true, Release.Version, Profile.Mods.Num(), FString()});
		if (!Installed.ContainsByPredicate([&Release](const FModInstallation& Mod)
		                                   { return Mod.Guid == Release.Guid && Mod.Version == Release.Version; }))
		{
			Missing.Add(MoveTemp(Release));
		}
	}
	if (!Missing.IsEmpty())
	{
		OutMissing = MoveTemp(Missing);
		return {EModManagementStatus::NotFound, TEXT("Install the missing mod pack releases before activation.")};
	}
	OutProfile = MoveTemp(Profile);
	return {};
}
} // namespace Mod::Management::Profiles
