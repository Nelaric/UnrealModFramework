// Copyright (c) 2026 Nelaric Contributors
// mod.io profiles, version-specific UMF metadata and platform selection.
#include "ModioCatalog.h"

#include "Misc/DateTime.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Policies/CondensedJsonPrintPolicy.h"

namespace Mod::Distribution::Modio
{
FObject ParseObject(const FString& Text)
{
	FObject Object;
	return !Text.IsEmpty() && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Object) ? Object
	                                                                                                   : nullptr;
}

FObject Child(const FJsonObject& Object, const TCHAR* Key)
{
	const FObject* Value = nullptr;
	return Object.TryGetObjectField(Key, Value) ? *Value : nullptr;
}

FString String(const FJsonObject& Object, const TCHAR* Key)
{
	FString Value;
	Object.TryGetStringField(Key, Value);
	return Value;
}

int64 Number(const FJsonObject& Object, const TCHAR* Key, int64 Default)
{
	int64 Value;
	return Object.TryGetNumberField(Key, Value) ? Value : Default;
}

bool IsServiceId(const FString& Value)
{
	if (Value.IsEmpty() || Value[0] == TEXT('0') || Value.Len() > 16)
	{
		return false;
	}
	for (TCHAR Character : Value)
	{
		if (Character < TEXT('0') || Character > TEXT('9'))
		{
			return false;
		}
	}
	return FCString::Atoi64(*Value) <= 9007199254740991LL;
}

FString PlatformName(FString Name)
{
	Name.ToLowerInline();
	if (Name == TEXT("win64") || Name == TEXT("windowsclient") || Name == TEXT("windowseditor"))
	{
		return TEXT("windows");
	}
	if (Name == TEXT("linuxarm64") || Name == TEXT("linuxclient"))
	{
		return TEXT("linux");
	}
	if (Name.StartsWith(TEXT("android_")))
	{
		return TEXT("android");
	}
	if (Name == TEXT("macos"))
	{
		return TEXT("mac");
	}
	if (Name == TEXT("playstation4") || Name == TEXT("playstation5"))
	{
		return TEXT("ps") + Name.Right(1);
	}
	static const TSet<FString> Platforms = {
	    TEXT("windows"), TEXT("mac"),         TEXT("linux"),         TEXT("android"),    TEXT("ios"),
	    TEXT("xboxone"), TEXT("xboxseriesx"), TEXT("ps4"),           TEXT("ps5"),        TEXT("switch"),
	    TEXT("oculus"),  TEXT("switch2"),     TEXT("windowsserver"), TEXT("linuxserver")};
	return Platforms.Contains(Name) ? Name : FString();
}

TArray<FString> MetadataPairs(const FGuid& Guid, const FString& GameVersion, const TArray<FString>& Categories)
{
	TArray<FString> Pairs;
	if (Guid.IsValid())
	{
		Pairs.Add(TEXT("umf_guid:") + Guid.ToString(EGuidFormats::DigitsWithHyphensLower));
	}
	if (!GameVersion.IsEmpty())
	{
		Pairs.Add(TEXT("umf_game_version:") + GameVersion);
	}
	for (const FString& Category : Categories)
	{
		Pairs.AddUnique(TEXT("umf_category:") + Category);
	}
	return Pairs;
}

static TArray<TSharedPtr<FJsonValue>> JsonStrings(const TArray<FString>& Values)
{
	TArray<TSharedPtr<FJsonValue>> Result;
	Result.Reserve(Values.Num());
	for (const FString& Value : Values)
	{
		Result.Add(MakeShared<FJsonValueString>(Value));
	}
	return Result;
}

FString MetadataBlob(const FModProviderRequest& Request, const TArray<FString>& Platforms)
{
	const FModListing& Listing = Request.Listing;
	TArray<FString> Dependencies;
	for (const FGuid& Guid : Listing.Dependencies)
	{
		if (Guid.IsValid())
		{
			Dependencies.AddUnique(Guid.ToString(EGuidFormats::DigitsWithHyphensLower));
		}
	}

	const TSharedRef<FJsonObject> Blob = MakeShared<FJsonObject>();
	Blob->SetStringField(TEXT("guid"), Listing.Guid.ToString(EGuidFormats::DigitsWithHyphensLower));
	Blob->SetBoolField(TEXT("native"), Listing.bNative);
	Blob->SetStringField(TEXT("license"), Listing.License);
	Blob->SetStringField(TEXT("author"), Listing.Author);
	Blob->SetStringField(TEXT("gameVersion"), Request.GameVersion);
	Blob->SetArrayField(TEXT("dependencies"), JsonStrings(Dependencies));
	Blob->SetArrayField(TEXT("categories"), JsonStrings(Listing.Categories));
	Blob->SetArrayField(TEXT("platforms"), JsonStrings(Platforms));
	FString Text;
	using FWriter = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>;
	FJsonSerializer::Serialize(Blob, FWriter::Create(&Text));
	return Text;
}

bool ReadPage(const FJsonObject& Object, TArray<FObject>& Rows, int32& Total)
{
	const TArray<TSharedPtr<FJsonValue>>* Data = nullptr;
	if (!Object.TryGetArrayField(TEXT("data"), Data) || !Object.TryGetNumberField(TEXT("result_total"), Total) ||
	    Total < Data->Num() || Number(Object, TEXT("result_count"), Data->Num()) != Data->Num())
	{
		return false;
	}
	for (const TSharedPtr<FJsonValue>& Row : *Data)
	{
		const FObject* Value = nullptr;
		if (!Row || !Row->TryGetObject(Value) || !Value->IsValid())
		{
			return false;
		}
		Rows.Add(*Value);
	}
	return true;
}

void ReadStatistics(const FJsonObject& Object, FModListing& Out)
{
	Out.Downloads = Number(Object, TEXT("downloads_total"));
	Out.Subscribers = Number(Object, TEXT("subscribers_total"));
	Object.TryGetNumberField(TEXT("ratings_weighted_aggregate"), Out.Rating);
}

namespace
{
FString Timestamp(int64 Seconds)
{
	return Seconds > 0 && Seconds <= FDateTime::MaxValue().ToUnixTimestamp()
	           ? FDateTime::FromUnixTimestamp(Seconds).ToIso8601()
	           : FString();
}

TArray<FObject> Objects(const FJsonObject& Object, const TCHAR* Key)
{
	TArray<FObject> Result;
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (Object.TryGetArrayField(Key, Values))
	{
		for (const TSharedPtr<FJsonValue>& Value : *Values)
		{
			const FObject* Entry = nullptr;
			if (Value && Value->TryGetObject(Entry) && Entry->IsValid())
			{
				Result.Add(*Entry);
			}
		}
	}
	return Result;
}

// A file may repeat the profile GUID, but it cannot change it.
bool MergeGuid(const FString& Value, FGuid& Guid)
{
	FGuid Declared;
	if (!FGuid::Parse(Value, Declared) || !Declared.IsValid() || (Guid.IsValid() && Guid != Declared))
	{
		return false;
	}
	Guid = Declared;
	return true;
}

bool ReadBlob(const FJsonObject& Object, FModListing& Listing)
{
	const FObject Blob = ParseObject(String(Object, TEXT("metadata_blob")));
	if (!Blob)
	{
		// Games may use a non-JSON blob for unrelated metadata.
		return true;
	}
	FString Guid;
	if (Blob->TryGetStringField(TEXT("guid"), Guid) && !MergeGuid(Guid, Listing.Guid))
	{
		return false;
	}
	Blob->TryGetBoolField(TEXT("native"), Listing.bNative);
	Blob->TryGetStringField(TEXT("license"), Listing.License);
	const FString Author = String(*Blob, TEXT("author"));
	if (!Author.IsEmpty())
	{
		Listing.Author = Author;
	}
	Blob->TryGetStringArrayField(TEXT("categories"), Listing.Categories);
	Blob->TryGetStringArrayField(TEXT("platforms"), Listing.Platforms);
	TArray<FString> Dependencies;
	if (Blob->TryGetStringArrayField(TEXT("dependencies"), Dependencies))
	{
		Listing.Dependencies.Reset();
		for (const FString& Text : Dependencies)
		{
			FGuid Dependency;
			if (!FGuid::Parse(Text, Dependency) || !Dependency.IsValid())
			{
				return false;
			}
			Listing.Dependencies.AddUnique(Dependency);
		}
	}
	return true;
}

bool ReadPlatforms(const FJsonObject& File, const FString& Target, FModListing& Listing)
{
	const TArray<FObject> Platforms = Objects(File, TEXT("platforms"));
	if (!Platforms.IsEmpty())
	{
		Listing.Platforms.Reset();
		for (const FObject& Entry : Platforms)
		{
			const FString Name = PlatformName(String(*Entry, TEXT("platform")));
			if (!Name.IsEmpty() && (Target.IsEmpty() || Number(*Entry, TEXT("status"), -1) == 1))
			{
				Listing.Platforms.AddUnique(Name);
			}
		}
		return Target.IsEmpty() || Listing.Platforms.Contains(Target);
	}

	// When per-platform filtering is off the service may omit platforms entirely.
	return Target.IsEmpty() || Listing.Platforms.IsEmpty() ||
	       Listing.Platforms.ContainsByPredicate([&Target](const FString& Name)
	                                             { return PlatformName(Name) == Target; });
}
} // namespace

bool ReadRelease(const FJsonObject& File, const FString& Platform, FModListing& Listing)
{
	if (Number(File, TEXT("id")) <= 0 || LexToString(Number(File, TEXT("mod_id"))) != Listing.ItemId)
	{
		return false;
	}
	FModListing Release = Listing;
	if (!ReadBlob(File, Release) || !ReadPlatforms(File, Platform, Release))
	{
		return false;
	}

	Release.Version = String(File, TEXT("version"));
	Release.Changelog = String(File, TEXT("changelog"));
	Release.Size = Number(File, TEXT("filesize"));
	Release.UpdatedAt = Timestamp(Number(File, TEXT("date_updated"), Number(File, TEXT("date_added"))));
	Release.PublishedAt = Timestamp(Number(File, TEXT("date_added")));
	const FObject Download = Child(File, TEXT("download"));
	Release.DownloadUrl = Download ? String(*Download, TEXT("binary_url")) : FString();
	Listing = MoveTemp(Release);
	return true;
}

bool ReadMod(const FJsonObject& Object, const FString& GameId, FName Provider, const FString& Platform,
             FModListing& Out)
{
	Out = FModListing();
	Out.ItemId = LexToString(Number(Object, TEXT("id")));
	Out.Provider = Provider;
	if (!IsServiceId(Out.ItemId) || LexToString(Number(Object, TEXT("game_id"))) != GameId)
	{
		return false;
	}

	Out.Name = String(Object, TEXT("name"));
	Out.Description = String(Object, TEXT("description_plaintext"));
	if (Out.Description.IsEmpty())
	{
		Out.Description = String(Object, TEXT("summary"));
	}
	if (const FObject User = Child(Object, TEXT("submitted_by")))
	{
		Out.Author = String(*User, TEXT("username"));
	}
	if (const FObject Logo = Child(Object, TEXT("logo")))
	{
		Out.PreviewUrl = String(*Logo, TEXT("original"));
	}
	if (const FObject Stats = Child(Object, TEXT("stats")))
	{
		ReadStatistics(*Stats, Out);
	}
	for (const FObject& Tag : Objects(Object, TEXT("tags")))
	{
		Out.Tags.AddUnique(String(*Tag, TEXT("name")));
	}
	for (const FObject& Pair : Objects(Object, TEXT("metadata_kvp")))
	{
		const FString Key = String(*Pair, TEXT("metakey"));
		const FString Value = String(*Pair, TEXT("metavalue"));
		if (Key == TEXT("umf_guid") || Key == TEXT("guid"))
		{
			if (!MergeGuid(Value, Out.Guid))
			{
				return false;
			}
		}
		else if (Key == TEXT("umf_category"))
		{
			Out.Categories.AddUnique(Value);
		}
	}
	if (!ReadBlob(Object, Out))
	{
		return false;
	}
	if (const FObject File = Child(Object, TEXT("modfile")); File && !File->Values.IsEmpty())
	{
		if (!ReadRelease(*File, Platform, Out))
		{
			return false;
		}
	}
	Out.UpdatedAt = Timestamp(Number(Object, TEXT("date_updated")));
	Out.PublishedAt = Timestamp(Number(Object, TEXT("date_live"), Number(Object, TEXT("date_added"))));
	return true;
}
} // namespace Mod::Distribution::Modio
