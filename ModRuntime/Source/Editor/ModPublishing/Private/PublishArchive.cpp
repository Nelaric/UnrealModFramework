// Copyright (c) 2026 Nelaric Contributors
/** @file PublishArchive.cpp
 * @brief Reads v6 author metadata independently of the game's installed
 * release and host platform.
 */
#include "PublishArchive.h"

#include "Containers/StringConv.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "ModPublishing.h"
#include "PublishingFiles.h"
#include "Serialization/Archive.h"
#include "Serialization/JsonSerializer.h"

namespace Mod::Publishing
{
namespace
{
constexpr uint64 HeaderSize = 64;
constexpr uint64 WireVersion = 6;

bool ReadJsonRange(FArchive& File, uint64 Offset, uint64 Size, TSharedPtr<FJsonObject>& Object)
{
	TArray<uint8> Bytes;
	Bytes.SetNumUninitialized(static_cast<int32>(Size));
	File.Seek(static_cast<int64>(Offset));
	File.Serialize(Bytes.GetData(), Bytes.Num());
	if (File.IsError() || Bytes.Contains(0))
	{
		return false;
	}
	const FUTF8ToTCHAR Decoded(reinterpret_cast<const ANSICHAR*>(Bytes.GetData()), Bytes.Num());
	const FString Text(Decoded.Length(), Decoded.Get());
	return FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Object) && Object.IsValid();
}

bool ReadMetadata(FArchive& File, TSharedPtr<FJsonObject>& Manifest, TSharedPtr<FJsonObject>& Index)
{
	constexpr uint8 Magic[] = {'U', 'M', 'F', 'M', 'O', 'D', 0, 0};
	uint8 Bytes[HeaderSize];
	if (File.TotalSize() < static_cast<int64>(HeaderSize))
	{
		return false;
	}
	File.Serialize(Bytes, HeaderSize);
	if (File.IsError() || FMemory::Memcmp(Bytes, Magic, sizeof(Magic)) != 0)
	{
		return false;
	}
	// The wire header is little-endian, including the combined version, flags and header size.
	const auto Word = [&Bytes](int32 Offset)
	{
		uint64 Value = 0;
		for (int32 I = 0; I < 8; ++I)
		{
			Value |= static_cast<uint64>(Bytes[Offset + I]) << (I * 8);
		}
		return Value;
	};
	const uint64 ManifestSize = Word(24);
	const uint64 IndexOffset = Word(32);
	const uint64 IndexSize = Word(40);
	const uint64 Size = static_cast<uint64>(File.TotalSize());
	return Word(8) == ((HeaderSize << 32) | WireVersion) && Word(16) == HeaderSize && Word(48) == Size &&
	       Word(56) == 0 && ManifestSize > 0 && ManifestSize <= 1024 * 1024 &&
	       IndexOffset > HeaderSize + ManifestSize && IndexOffset <= Size && IndexSize > 0 &&
	       IndexSize <= 64 * 1024 * 1024 && IndexSize == Size - IndexOffset &&
	       ReadJsonRange(File, HeaderSize, ManifestSize, Manifest) &&
	       ReadJsonRange(File, IndexOffset, IndexSize, Index);
}

bool ReadReferences(const FJsonObject& Extensions, const TCHAR* Group, const TCHAR* Key, FModListing& Listing)
{
	const TArray<TSharedPtr<FJsonValue>>* Dependencies = nullptr;
	if (!Extensions.TryGetArrayField(Group, Dependencies))
	{
		return !Extensions.HasField(Group);
	}
	for (const TSharedPtr<FJsonValue>& Value : *Dependencies)
	{
		const TSharedPtr<FJsonObject>* Dependency = nullptr;
		FString Id;
		FGuid Guid;
		bool bRequired = true;
		if (!Value->TryGetObject(Dependency) || !(*Dependency)->TryGetStringField(Key, Id) || !FGuid::Parse(Id, Guid) ||
		    !Guid.IsValid() || Guid == Listing.Guid ||
		    ((*Dependency)->HasField(TEXT("required")) && !(*Dependency)->TryGetBoolField(TEXT("required"), bRequired)))
		{
			return false;
		}
		if (bRequired)
		{
			Listing.Dependencies.AddUnique(Guid);
		}
	}
	return true;
}

bool ReadDependencies(const FJsonObject& Manifest, FModListing& Listing)
{
	const TSharedPtr<FJsonObject>* Extensions = nullptr;
	return !Manifest.HasField(TEXT("extensions")) ||
	       (Manifest.TryGetObjectField(TEXT("extensions"), Extensions) &&
	        ReadReferences(**Extensions, TEXT("dependencies"), TEXT("guid"), Listing) &&
	        ReadReferences(**Extensions, TEXT("services"), TEXT("provider"), Listing));
}

bool IsModVersion(const FString& Version)
{
	TArray<FString> Parts;
	Version.ParseIntoArray(Parts, TEXT("."), false);
	if (Parts.Num() != 3 || Version.Len() > 64)
	{
		return false;
	}
	for (const FString& Part : Parts)
	{
		if (Part.IsEmpty() || (Part.Len() > 1 && Part[0] == TEXT('0')))
		{
			return false;
		}
		for (const TCHAR Digit : Part)
		{
			if (Digit < TEXT('0') || Digit > TEXT('9'))
			{
				return false;
			}
		}
	}
	return true;
}

bool ReadIdentity(const FJsonObject& Manifest, FModListing& Listing)
{
	FString Format, Id;
	double Schema = 0;
	return Manifest.TryGetStringField(TEXT("format"), Format) && Format == TEXT("UMF.ModPackage") &&
	       Manifest.TryGetNumberField(TEXT("schemaVersion"), Schema) && Schema == WireVersion &&
	       Manifest.TryGetStringField(TEXT("guid"), Id) && FGuid::Parse(Id, Listing.Guid) && Listing.Guid.IsValid() &&
	       Id.Equals(Listing.Guid.ToString(EGuidFormats::DigitsLower), ESearchCase::CaseSensitive) &&
	       Manifest.TryGetStringField(TEXT("name"), Listing.Name) && !Listing.Name.IsEmpty() &&
	       Manifest.TryGetStringField(TEXT("version"), Listing.Version) && IsModVersion(Listing.Version) &&
	       Manifest.TryGetBoolField(TEXT("native"), Listing.bNative) && ReadDependencies(Manifest, Listing);
}

bool ReadTargets(const FJsonObject& Index, FModProviderRequest& Request)
{
	const TArray<TSharedPtr<FJsonValue>>* Targets = nullptr;
	if (!Index.TryGetArrayField(TEXT("targets"), Targets) || Targets->IsEmpty())
	{
		return false;
	}
	for (const TSharedPtr<FJsonValue>& Target : *Targets)
	{
		const TSharedPtr<FJsonObject>* Group = nullptr;
		const TSharedPtr<FJsonObject>* Release = nullptr;
		TSharedPtr<FJsonObject> Profile;
		FString ProfileText, Platform, GameVersion;
		if (!Target->TryGetObject(Group) || !(*Group)->TryGetStringField(TEXT("profile"), ProfileText) ||
		    !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(ProfileText), Profile) || !Profile.IsValid() ||
		    !Profile->TryGetObjectField(TEXT("release"), Release) ||
		    !(*Release)->TryGetStringField(TEXT("targetPlatform"), Platform) || Platform.IsEmpty() ||
		    (Request.Listing.bNative && (Platform == TEXT("Android") || Platform == TEXT("IOS"))) ||
		    !(*Release)->TryGetStringField(TEXT("baseReleaseVersion"), GameVersion) || GameVersion.IsEmpty() ||
		    (!Request.GameVersion.IsEmpty() && Request.GameVersion != GameVersion))
		{
			return false;
		}
		Request.Listing.Platforms.AddUnique(Platform);
		Request.GameVersion = GameVersion;
	}
	if (Request.Listing.Platforms.Num() == 1)
	{
		Request.Platform = Request.Listing.Platforms[0];
	}
	return true;
}
} // namespace

bool ReadArchive(const FString& Path, FModProviderRequest& Request, FString& Error)
{
	Request.FilePath = Files::EditorPath(Path);
	Request.Operation = EModProviderOperation::Publish;
	if (!FPaths::GetExtension(Request.FilePath).Equals(TEXT("mod"), ESearchCase::IgnoreCase))
	{
		Error = TEXT("Select a .mod archive: ") + Request.FilePath;
		return false;
	}
	TUniquePtr<FArchive> File(IFileManager::Get().CreateFileReader(*Request.FilePath));
	TSharedPtr<FJsonObject> Manifest, Index;
	if (!File || !ReadMetadata(*File, Manifest, Index) || !ReadIdentity(*Manifest, Request.Listing) ||
	    !ReadTargets(*Index, Request))
	{
		Error = TEXT("Cannot read v6 Mod identity or target metadata: ") + Request.FilePath;
		return false;
	}
	Request.Listing.Size = File->TotalSize();
	return true;
}
} // namespace Mod::Publishing

bool UModPublishingLibrary::ReadModListing(const FString& FilePath, FModListing& Listing, FString& Error)
{
	Error.Reset();
	FModProviderRequest Request;
	const bool bRead = Mod::Publishing::ReadArchive(FilePath, Request, Error);
	Listing = bRead ? MoveTemp(Request.Listing) : FModListing();
	return bRead;
}
