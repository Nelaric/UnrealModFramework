// Copyright (c) 2026 Nelaric Contributors
/** @file PublishArchive.cpp
 * @brief Checks ModPublishing metadata without a local game installation.
 */
#include "PublishArchive.h"

#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "ModPublishing.h"
#include "ModPackageFormat.h"
#include "ModPortableContent.h"
#include "PublishingFiles.h"
#include "Serialization/Archive.h"

namespace Mod::Publishing
{
namespace
{
using namespace Mod::PackageWire;

bool ReadMetadata(FArchive& File, FArchiveLayout& Layout, TSharedPtr<FJsonObject>& Manifest,
                  TSharedPtr<FJsonObject>& Index)
{
	if (File.TotalSize() < HeaderSize)
	{
		return false;
	}
	uint8 Header[HeaderSize];
	File.Serialize(Header, HeaderSize);
	if (File.IsError() || !DecodeHeader(MakeArrayView(Header), static_cast<uint64>(File.TotalSize()), Layout))
	{
		return false;
	}
	TArray<uint8> Bytes;
	Bytes.SetNumUninitialized(static_cast<int32>(Layout.ManifestSize));
	File.Serialize(Bytes.GetData(), Bytes.Num());
	if (File.IsError() || !ReadMetadataObject(Bytes, Manifest))
	{
		return false;
	}
	const FString Digest = ModContent::Digest(Bytes);
	Bytes.SetNumUninitialized(static_cast<int32>(Layout.IndexSize));
	File.Seek(static_cast<int64>(Layout.IndexOffset));
	File.Serialize(Bytes.GetData(), Bytes.Num());
	FString Declared;
	return !File.IsError() && ReadMetadataObject(Bytes, Index) && ReadToken(*Index, TEXT("manifestSha256"), Declared) &&
	       Digest.Equals(Declared, ESearchCase::CaseSensitive);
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
		if (!Value || !Value->TryGetObject(Dependency) || !*Dependency || !ReadToken(**Dependency, Key, Id) ||
		    !FGuid::Parse(Id, Guid) || !Guid.IsValid() || Guid == Listing.Guid ||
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
	       (Manifest.TryGetObjectField(TEXT("extensions"), Extensions) && *Extensions &&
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
	FString Format, Id, Root, SourceDigest;
	return ReadToken(Manifest, TEXT("format"), Format) &&
	       Format.Equals(TEXT("UMF.ModPackage"), ESearchCase::CaseSensitive) && ReadToken(Manifest, TEXT("guid"), Id) &&
	       FGuid::Parse(Id, Listing.Guid) && Listing.Guid.IsValid() &&
	       Id.Equals(Listing.Guid.ToString(EGuidFormats::DigitsLower), ESearchCase::CaseSensitive) &&
	       ReadToken(Manifest, TEXT("packageRoot"), Root) &&
	       Root.Equals(TEXT("/Mod_") + Id + TEXT("/"), ESearchCase::CaseSensitive) &&
	       ReadToken(Manifest, TEXT("sourceSha256"), SourceDigest) &&
	       IsArchiveDigest(SourceDigest, Manifest.HasField(TEXT("portableContent"))) &&
	       ReadToken(Manifest, TEXT("name"), Listing.Name) && ReadToken(Manifest, TEXT("version"), Listing.Version) &&
	       IsModVersion(Listing.Version) && !Manifest.HasField(TEXT("native")) && ReadDependencies(Manifest, Listing);
}

bool ReadTarget(const FArchiveLayout& Layout, const FJsonObject& Manifest, const FJsonObject& Index,
                FModProviderRequest& Request)
{
	FArchivePrograms Programs;
	FArchiveIndex Payloads;
	const TSharedPtr<FJsonObject>* Game = nullptr;
	if (!ReadGameIdentity(Manifest, Game) || !ReadPrograms(Manifest, Layout.Version, Programs) ||
	    !ReadPayloadIndex(Index, Layout, Programs, Payloads))
	{
		return false;
	}
	Request.Listing.bNative = false;
	Request.Listing.Platforms.Reset();
	Request.Platform.Reset();
	Request.GameVersion = (*Game)->GetStringField(TEXT("baseReleaseVersion"));
	if (!Programs.bCooked)
	{
		// Keep the file platform-neutral, but advertise all supported hosts.
		// Providers may treat an empty target list as author-platform only.
		for (const auto& Supported : SupportedCookTargets)
		{
			Request.Listing.Platforms.AddUnique(Supported.Platform);
		}
		return true;
	}
	const auto& Target = Manifest.GetObjectField(TEXT("target"));
	FString Platform, Architecture, Cook;
	if (!Target->TryGetStringField(TEXT("platform"), Platform) ||
	    !Target->TryGetStringField(TEXT("architecture"), Architecture) ||
	    !Target->TryGetStringField(TEXT("cookPlatform"), Cook))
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
	FArchiveLayout Layout;
	TSharedPtr<FJsonObject> Manifest, Index;
	if (!File || !ReadMetadata(*File, Layout, Manifest, Index) || !ReadIdentity(*Manifest, Request.Listing) ||
	    !ReadTarget(Layout, *Manifest, *Index, Request))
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
