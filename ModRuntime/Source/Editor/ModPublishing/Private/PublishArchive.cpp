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
#include "ModPackageFormat.h"
#include "PublishingFiles.h"
#include "Serialization/Archive.h"
#include "Serialization/JsonSerializer.h"

namespace Mod::Publishing
{
namespace
{
using namespace Mod::PackageWire;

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
	if (File.TotalSize() < HeaderSize)
	{
		return false;
	}
	uint8 Bytes[HeaderSize];
	File.Serialize(Bytes, HeaderSize);
	FArchiveLayout Layout;
	return !File.IsError() && DecodeHeader(MakeArrayView(Bytes), static_cast<uint64>(File.TotalSize()), Layout) &&
	       ReadJsonRange(File, HeaderSize, Layout.ManifestSize, Manifest) &&
	       ReadJsonRange(File, Layout.IndexOffset, Layout.IndexSize, Index);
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
	       !Manifest.HasField(TEXT("native")) && ReadDependencies(Manifest, Listing);
}

bool ReadTarget(const FJsonObject& Manifest, const FJsonObject& Index, FModProviderRequest& Request)
{
	bool bWasm = false, bContent = false;
	const TSharedPtr<FJsonObject>* Game = nullptr;
	if (!ReadGameIdentity(Manifest, Game) || !ReadPrograms(Manifest, bWasm, bContent) ||
	    Index.Values.Num() != 1 + int32(bWasm) + int32(bContent) ||
	    !Index.HasTypedField<EJson::String>(TEXT("manifestSha256")) ||
	    Index.HasTypedField<EJson::Object>(TEXT("wasm")) != bWasm ||
	    Index.HasTypedField<EJson::Array>(TEXT("entries")) != bContent)
	{
		return false;
	}
	Request.Listing.bNative = false;
	Request.Listing.Platforms.Reset();
	Request.Platform.Reset();
	Request.GameVersion = (*Game)->GetStringField(TEXT("baseReleaseVersion"));
	if (!bContent)
	{
		// An empty platform filter allows compatible games on every supported host.
		return true;
	}
	const auto& Target = Manifest.GetObjectField(TEXT("target"));
	FString Platform, Architecture, Cook;
	if (!Target->TryGetStringField(TEXT("platform"), Platform) ||
	    !Target->TryGetStringField(TEXT("architecture"), Architecture) ||
	    !Target->TryGetStringField(TEXT("cookPlatform"), Cook) || Index.GetArrayField(TEXT("entries")).IsEmpty())
	{
		return false;
	}
	for (const auto& Supported : SupportedCookTargets)
	{
		if (Platform.Equals(Supported.Platform, ESearchCase::CaseSensitive) &&
		    Architecture.Equals(Supported.Architecture, ESearchCase::CaseSensitive) &&
		    Cook.Equals(Supported.CookPlatform, ESearchCase::CaseSensitive))
		{
			Request.Listing.Platforms.Add(Platform);
			Request.Platform = Platform;
			return true;
		}
	}
	return false;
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
	    !ReadTarget(*Manifest, *Index, Request))
	{
		Error = TEXT("Cannot read Mod identity or target metadata: ") + Request.FilePath;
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
