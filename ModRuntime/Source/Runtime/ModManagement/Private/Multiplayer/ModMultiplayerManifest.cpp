// Copyright (c) 2026 Nelaric Contributors
/** @file ModMultiplayerManifest.cpp
 * @brief Strict schema 1 exchange and trusted local dedicated server
 * configuration.
 */
#include "ModMultiplayerManifest.h"

#include "ModMultiplayerSubsystem.h"

#include "Containers/Set.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/FileManager.h"
#include "Misc/ConfigCacheIni.h"
#include "ModGameConfig.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "ModPackageExtensions.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace Mod::Management::Multiplayer
{
constexpr int32 MaxManifestChars = 256 * 1024;
constexpr int32 MaxManifestMods = 512;
constexpr int32 MaxManifestProviders = 64;

// Wire tokens are independent of reflected enum ordinals and localization.
const TCHAR* RequirementName(EModMultiplayerRequirement Requirement)
{
	switch (Requirement)
	{
	case EModMultiplayerRequirement::Required:
		return TEXT("Required");
	case EModMultiplayerRequirement::Optional:
		return TEXT("Optional");
	case EModMultiplayerRequirement::ClientOnly:
		return TEXT("ClientOnly");
	case EModMultiplayerRequirement::ServerOnly:
		return TEXT("ServerOnly");
	default:
		return nullptr;
	}
}

bool ParseRequirement(const FString& Token, EModMultiplayerRequirement& Requirement)
{
	for (const auto Candidate : {EModMultiplayerRequirement::Required, EModMultiplayerRequirement::Optional,
	                             EModMultiplayerRequirement::ClientOnly, EModMultiplayerRequirement::ServerOnly})
	{
		if (Token == RequirementName(Candidate))
		{
			Requirement = Candidate;
			return true;
		}
	}
	return false;
}

bool ParseGuid(const FString& Text, FGuid& Guid)
{
	return FGuid::ParseExact(Text, EGuidFormats::Digits, Guid) ||
	       FGuid::ParseExact(Text, EGuidFormats::DigitsWithHyphens, Guid);
}

bool ValidText(const FString& Text, int32 MaxLength)
{
	if (Text.Len() > MaxLength)
	{
		return false;
	}
	for (const TCHAR Character : Text)
	{
		if (Character < TEXT(' '))
		{
			return false;
		}
	}
	return true;
}

bool ReadEntry(const FJsonObject& Object, FModMultiplayerEntry& Entry)
{
	if (!Object.HasTypedField<EJson::String>(TEXT("guid")) ||
	    !ParseGuid(Object.GetStringField(TEXT("guid")), Entry.Guid))
	{
		return false;
	}

	for (const auto& Field : Object.Values)
	{
		if (!Field.Value.IsValid() || Field.Value->Type != EJson::String)
		{
			return false;
		}
		if (Field.Key == TEXT("version"))
		{
			Entry.Version = Field.Value->AsString();
		}
		else if (Field.Key == TEXT("requirement"))
		{
			if (!ParseRequirement(Field.Value->AsString(), Entry.Requirement))
			{
				return false;
			}
		}
		else if (Field.Key == TEXT("displayName"))
		{
			Entry.DisplayName = Field.Value->AsString();
		}
		else if (Field.Key != TEXT("guid"))
		{
			// The wire format has no paths, item locators, provider endpoints or download URLs.
			return false;
		}
	}
	return true;
}

bool ReadDocument(const FJsonObject& Root, FModMultiplayerManifest& Manifest, FString& Error)
{
	const TArray<TSharedPtr<FJsonValue>>* Mods = nullptr;
	const bool bHasProviders = Root.HasField(TEXT("allowedProviders"));
	if (Root.Values.Num() != (bHasProviders ? 3 : 2) || !Root.HasTypedField<EJson::Number>(TEXT("schemaVersion")) ||
	    Root.GetNumberField(TEXT("schemaVersion")) != 1.0 || !Root.TryGetArrayField(TEXT("mods"), Mods) ||
	    Mods->Num() > MaxManifestMods)
	{
		Error = TEXT("Expected a schemaVersion 1 Mod manifest with a bounded mods array.");
		return false;
	}

	for (const auto& Value : *Mods)
	{
		FModMultiplayerEntry& Entry = Manifest.Mods.AddDefaulted_GetRef();
		if (!Value.IsValid() || Value->Type != EJson::Object || !ReadEntry(*Value->AsObject(), Entry))
		{
			Error = FString::Printf(TEXT("Invalid Mod manifest entry at index %d."), Manifest.Mods.Num() - 1);
			return false;
		}
	}
	if (!bHasProviders)
	{
		return true;
	}

	const TArray<TSharedPtr<FJsonValue>>* Providers = nullptr;
	if (!Root.TryGetArrayField(TEXT("allowedProviders"), Providers) || Providers->Num() > MaxManifestProviders)
	{
		Error = TEXT("Invalid allowedProviders array.");
		return false;
	}
	for (const auto& Value : *Providers)
	{
		if (!Value.IsValid() || Value->Type != EJson::String)
		{
			Error = TEXT("Expected a provider instance name.");
			return false;
		}
		Manifest.AllowedProviders.Add(Value->AsString());
	}
	return true;
}

bool ParseServerMod(const FString& Line, FModMultiplayerEntry& Entry)
{
	TArray<FString> Fields;
	Line.ParseIntoArray(Fields, TEXT(","), false);
	if (Fields.IsEmpty() || Fields.Num() > 3 || !ParseGuid(Fields[0].TrimStartAndEnd(), Entry.Guid))
	{
		return false;
	}
	if (Fields.Num() >= 2)
	{
		Entry.Version = Fields[1].TrimStartAndEnd();
	}
	return Fields.Num() < 3 || ParseRequirement(Fields[2].TrimStartAndEnd(), Entry.Requirement);
}
} // namespace Mod::Management::Multiplayer

bool UModMultiplayerSubsystem::ValidateManifest(const FModMultiplayerManifest& Manifest, FString& Error)
{
	using namespace Mod::Management::Multiplayer;
	Error.Reset();
	if (Manifest.SchemaVersion != 1 || Manifest.Mods.Num() > MaxManifestMods ||
	    Manifest.AllowedProviders.Num() > MaxManifestProviders)
	{
		Error = TEXT("Unsupported Mod manifest schema or too many entries.");
		return false;
	}

	TSet<FGuid> Identities;
	for (const FModMultiplayerEntry& Entry : Manifest.Mods)
	{
		if (!Entry.Guid.IsValid() || Identities.Contains(Entry.Guid))
		{
			Error = TEXT("A Mod manifest requires distinct, nonzero GUIDs.");
			return false;
		}
		if (!RequirementName(Entry.Requirement) || !ValidText(Entry.DisplayName, 256) ||
		    (!Entry.Version.IsEmpty() &&
		     (Entry.Version.Len() > 64 || !Mod::Loader::FVersionRange{}.Contains(Entry.Version))))
		{
			Error = FString::Printf(TEXT("Invalid Mod requirement, display name or version for %s."),
			                        *Entry.Guid.ToString());
			return false;
		}
		Identities.Add(Entry.Guid);
	}

	for (const FString& Name : Manifest.AllowedProviders)
	{
		if (Name.TrimStartAndEnd().IsEmpty() || !ValidText(Name, 128) || Name.Contains(TEXT(":")) ||
		    Name.Contains(TEXT("/")) || Name.Contains(TEXT("\\")))
		{
			Error = TEXT("Allowed providers must be instance names.");
			return false;
		}
	}
	return true;
}

bool UModMultiplayerSubsystem::EncodeManifest(const FModMultiplayerManifest& Manifest, FString& Json,
                                              FString& Error) const
{
	using namespace Mod::Management::Multiplayer;
	Json.Reset();
	if (!ValidateManifest(Manifest, Error))
	{
		return false;
	}

	const auto Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Json);
	Writer->WriteObjectStart();
	Writer->WriteValue(TEXT("schemaVersion"), Manifest.SchemaVersion);
	Writer->WriteArrayStart(TEXT("mods"));
	for (const FModMultiplayerEntry& Entry : Manifest.Mods)
	{
		Writer->WriteObjectStart();
		Writer->WriteValue(TEXT("guid"), Entry.Guid.ToString(EGuidFormats::Digits).ToLower());
		Writer->WriteValue(TEXT("version"), Entry.Version);
		Writer->WriteValue(TEXT("requirement"), FString(RequirementName(Entry.Requirement)));
		if (!Entry.DisplayName.IsEmpty())
		{
			Writer->WriteValue(TEXT("displayName"), Entry.DisplayName);
		}
		Writer->WriteObjectEnd();
	}
	Writer->WriteArrayEnd();
	if (!Manifest.AllowedProviders.IsEmpty())
	{
		Writer->WriteArrayStart(TEXT("allowedProviders"));
		for (const FString& Name : Manifest.AllowedProviders)
		{
			Writer->WriteValue(Name);
		}
		Writer->WriteArrayEnd();
	}
	Writer->WriteObjectEnd();
	if (!Writer->Close() || Json.Len() > MaxManifestChars)
	{
		Json.Reset();
		Error = TEXT("The encoded Mod manifest exceeds the exchange limit.");
		return false;
	}
	return true;
}

bool UModMultiplayerSubsystem::DecodeManifest(const FString& Json, FModMultiplayerManifest& Manifest,
                                              FString& Error) const
{
	using namespace Mod::Management::Multiplayer;
	TSharedPtr<FJsonObject> Root;
	if (Json.IsEmpty() || Json.Len() > MaxManifestChars ||
	    !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root.IsValid())
	{
		Error = TEXT("Empty, oversized or malformed Mod manifest JSON.");
		return false;
	}
	FModMultiplayerManifest Parsed;
	if (!ReadDocument(*Root, Parsed, Error) || !ValidateManifest(Parsed, Error))
	{
		return false;
	}
	Manifest = MoveTemp(Parsed);
	return true;
}

bool UModMultiplayerSubsystem::ReadServerManifest(FModMultiplayerManifest& Manifest, FString& Error) const
{
	using namespace Mod::Management::Multiplayer;
	FModMultiplayerManifest Parsed;
	FString Path;
	TArray<FString> Lines;
	GConfig->GetString(TEXT("ModManagement"), TEXT("ServerManifest"), Path, Mod::GameModIni());
	GConfig->GetArray(TEXT("ModManagement"), TEXT("ServerMods"), Lines, Mod::GameModIni());
	if (!Path.IsEmpty())
	{
		if (Path.Contains(TEXT("://")))
		{
			Error = TEXT("ServerManifest must name a local file.");
			return false;
		}
		if (FPaths::IsRelative(Path))
		{
			Path = FPaths::Combine(FPaths::ProjectDir(), Path);
		}
		const int64 Size = IFileManager::Get().FileSize(*Path);
		FString Json;
		if (Size <= 0 || Size > 4LL * MaxManifestChars || !FFileHelper::LoadFileToString(Json, *Path))
		{
			Error = FString::Printf(TEXT("Unable to read a bounded server Mod manifest from %s."), *Path);
			return false;
		}
		if (!DecodeManifest(Json, Parsed, Error))
		{
			return false;
		}
	}

	for (const FString& Line : Lines)
	{
		if (Parsed.Mods.Num() >= MaxManifestMods || !ParseServerMod(Line, Parsed.Mods.AddDefaulted_GetRef()))
		{
			Error = TEXT("Invalid ServerMods list. Expected Guid[,Version[,Requirement]] per entry.");
			return false;
		}
	}
	// INI additions can duplicate an identity that was valid in the file alone.
	if (!Lines.IsEmpty() && !ValidateManifest(Parsed, Error))
	{
		return false;
	}
	Error.Reset();
	Manifest = MoveTemp(Parsed);
	return true;
}
