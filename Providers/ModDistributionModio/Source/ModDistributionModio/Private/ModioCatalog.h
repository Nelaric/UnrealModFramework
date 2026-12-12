// Copyright (c) 2026 Nelaric Contributors
/** @file ModioCatalog.h
 * @brief Translates the mod.io v1 catalog and UMF publisher metadata at the REST boundary.
 */
#pragma once

#include "ModProvider.h"

#include "Dom/JsonObject.h"

/// Private protocol conversions shared by catalog reads and publication.
namespace Mod::Distribution::Modio
{
/// A JSON object owned independently of its HTTP response.
using FObject = TSharedPtr<FJsonObject>;

/// Parses an object, returning null for empty, malformed or non-object JSON.
FObject ParseObject(const FString& Text);

/// Reads an optional object, returning null on a missing or mistyped field.
FObject Child(const FJsonObject& Object, const TCHAR* Key);

/// Reads an optional string, returning an empty value on failure.
FString String(const FJsonObject& Object, const TCHAR* Key);

/// Reads an integer, using Default when a field is absent or invalid.
int64 Number(const FJsonObject& Object, const TCHAR* Key, int64 Default = 0);

/// Accepts only canonical positive decimal IDs representable exactly in the REST JSON response.
bool IsServiceId(const FString& Value);

/// Returns the mod.io platform header for an engine or service platform, empty if unsupported.
FString PlatformName(FString Name);

/// Returns the searchable profile metadata for a selection. An invalid GUID omits the identity filter.
TArray<FString> MetadataPairs(const FGuid& Guid, const FString& GameVersion, const TArray<FString>& Categories);

/// Encodes the release-specific fields shared by the profile and file metadata blobs.
FString MetadataBlob(const FModProviderRequest& Request, const TArray<FString>& Platforms);

/// Extracts all rows and the server total. Malformed pages fail as a unit to protect subscription sync.
bool ReadPage(const FJsonObject& Object, TArray<FObject>& Rows, int32& Total);

/// Copies the service's cumulative counters and weighted percentage rating.
void ReadStatistics(const FJsonObject& Object, FModListing& Out);

/** @brief Maps a profile for one configured game. Missing publisher identity stays unknown.
 * @validation Rejects invalid remote IDs, cross-game results and conflicting identity declarations.
 * @failure Discard Out on failure.
 */
bool ReadMod(const FJsonObject& Object, const FString& GameId, FName Provider, const FString& Platform, FModListing& Out);

/** @brief Applies one release to its parent profile.
 * @pre Listing carries the resolved mod.io mod ID.
 * @validation Checks file identity and any declared target platforms. Empty Platform permits a pending upload.
 * @failure Leaves Listing unchanged on incompatible or malformed releases.
 */
bool ReadRelease(const FJsonObject& File, const FString& Platform, FModListing& Listing);
} // namespace Mod::Distribution::Modio
