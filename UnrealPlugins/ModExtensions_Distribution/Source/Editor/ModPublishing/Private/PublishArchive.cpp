// Copyright (c) 2026 Nelaric Contributors
/** @file PublishArchive.cpp
 * @brief Reads host-independent UMFMOD metadata for publication.
 */
#include "PublishArchive.h"

#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "ModArchiveInspection.h"
#include "ModPublishing.h"
#include "ModPackageFormat.h"
#include "PublishingFiles.h"
#include "Serialization/Archive.h"

namespace Mod::Publishing
{
namespace
{
using namespace Mod::PackageWire;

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

bool ReadIdentity(const FJsonObject& Manifest, FModListing& Listing)
{
	// ReadArchiveManifest already validated the canonical identity.
	Listing.Name = Manifest.GetStringField(TEXT("name"));
	Listing.Version = Manifest.GetStringField(TEXT("version"));
	return FGuid::Parse(Manifest.GetStringField(TEXT("guid")), Listing.Guid) && ReadDependencies(Manifest, Listing);
}

bool ReadTarget(const FJsonObject& Manifest, FModProviderRequest& Request)
{
	Request.Listing.bNative = false;
	Request.Listing.Platforms.Reset();
	Request.Platform.Reset();
	Request.GameVersion = Manifest.GetObjectField(TEXT("game"))->GetStringField(TEXT("baseReleaseVersion"));
	if (Manifest.HasField(TEXT("portableContent")))
	{
		// Keep one archive for all supported hosts. Providers use this
		// list for discovery even when the upload has no single target.
		for (const auto& Supported : SupportedCookTargets)
		{
			if (SupportsPortableTarget(Supported))
			{
				Request.Listing.Platforms.AddUnique(Supported.Platform);
			}
		}
		return !Request.Listing.Platforms.IsEmpty();
	}
	if (!Manifest.HasField(TEXT("target")))
	{
		// Pure programs keep their unrestricted platform filter.
		return true;
	}
	const auto& Target = Manifest.GetObjectField(TEXT("target"));
	FString Platform, Architecture, Cook, Backend, Engine;
	if (Target->Values.Num() != 5 || !ReadToken(*Target, TEXT("platform"), Platform) ||
	    !ReadToken(*Target, TEXT("architecture"), Architecture) || !ReadToken(*Target, TEXT("cookPlatform"), Cook) ||
	    !ReadToken(*Target, TEXT("engineVersion"), Engine) || !ReadToken(*Target, TEXT("backend"), Backend) ||
	    !(Backend.Equals(TEXT("Pak"), ESearchCase::CaseSensitive) ||
	      Backend.Equals(TEXT("IoStore"), ESearchCase::CaseSensitive)))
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
	const auto Manifest = File ? Mod::Loader::ReadArchiveManifest(*File) : nullptr;
	if (!Manifest || !ReadIdentity(*Manifest, Request.Listing) || !ReadTarget(*Manifest, Request))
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
