// Copyright (c) 2026 Nelaric Contributors
/** @file ModioCatalog.h
 * @brief Translates the mod.io v1 catalog and UMF publisher metadata at the
 * REST boundary.
 */
#pragma once

#include "ModProvider.h"

#include "Dom/JsonObject.h"

/// Private protocol conversions shared by catalog reads and publication.
namespace Mod::Distribution::Modio
{
/// A JSON object owned independently of its HTTP response.
using FObject = TSharedPtr<FJsonObject>;

/** @brief Parses an object, returning null for empty, malformed or
 * non-object JSON.
 * @param Text UTF-8 document text.
 */
FObject ParseObject(const FString& Text);

/** @brief Reads an optional object, returning null on a missing or mistyped
 * field.
 * @param Key Field name in the source object.
 * @param Object JSON object for this operation.
 */
FObject Child(const FJsonObject& Object, const TCHAR* Key);

/** @brief Reads an optional string, returning an empty value on failure.
 * @param Key Field name in the source object.
 * @param Object JSON object for this operation.
 */
FString String(const FJsonObject& Object, const TCHAR* Key);

/** @brief Reads an integer, using Default when a field is absent or invalid.
 * @param Default Fallback for an absent field.
 * @param Key Field name in the source object.
 * @param Object JSON object for this operation.
 */
int64 Number(const FJsonObject& Object, const TCHAR* Key, int64 Default = 0);

/** @brief Accepts only canonical positive decimal IDs representable exactly
 * in the REST JSON response.
 * @param Value Field value being read or written.
 * @return True for a usable service identifier.
 */
bool IsServiceId(const FString& Value);

/** @brief Returns the mod.io platform header for an engine or service
 * platform, empty if unsupported.
 * @param Name Name to validate or resolve.
 */
FString PlatformName(FString Name);

/** @brief Returns the searchable profile metadata for a selection. An
 * invalid GUID omits the identity filter.
 * @param Categories Category labels associated with the listing.
 * @param GameVersion Game release used for compatibility.
 * @param Guid Persistent identity assigned by the Mod author.
 */
TArray<FString> MetadataPairs(const FGuid& Guid, const FString& GameVersion, const TArray<FString>& Categories);

/** @brief Encodes the release-specific fields shared by the profile and file
 * metadata blobs.
 * @param Platforms Cooked targets supported by the release.
 * @param Request Parameters for the current operation.
 */
FString MetadataBlob(const FModProviderRequest& Request, const TArray<FString>& Platforms);

/** @brief Extracts all rows and the server total. Malformed pages fail as a
 * unit to protect subscription sync.
 * @param Object JSON object for this operation.
 * @param Rows Receives the decoded result page.
 * @param Total Total count reported by the source when available.
 * @return True when the service returned a valid result page.
 */
bool ReadPage(const FJsonObject& Object, TArray<FObject>& Rows, int32& Total);

/** @brief Copies the service's cumulative counters and weighted percentage
 * rating.
 * @param Object JSON object for this operation.
 * @param Out Destination for the decoded value or transferred bytes.
 */
void ReadStatistics(const FJsonObject& Object, FModListing& Out);

/** @brief Maps a profile for one configured game. Missing publisher identity
 * stays unknown.
 * @validation Rejects invalid remote IDs, cross-game results and
 * conflicting identity declarations.
 * @failure Discard Out on failure.
 * @param GameId Target game's published identity.
 * @param Object JSON object for this operation.
 * @param Out Destination for the decoded value or transferred bytes.
 * @param Platform Selected game target.
 * @param Provider Configured distribution instance name.
 * @return True if the service record describes a Mod.
 */
bool ReadMod(const FJsonObject& Object, const FString& GameId, FName Provider, const FString& Platform,
             FModListing& Out);

/** @brief Applies one release to its parent profile.
 * @pre Listing carries the resolved mod.io mod ID.
 * @validation Checks file identity and any declared target platforms. Empty
 * Platform permits a pending upload.
 * @failure Leaves Listing unchanged on incompatible or malformed releases.
 * @param File Remote file descriptor for the selected release.
 * @param Listing Listing metadata for the selected release.
 * @param Platform Selected game target.
 * @return True if the requested release could be decoded.
 */
bool ReadRelease(const FJsonObject& File, const FString& Platform, FModListing& Listing);
} // namespace Mod::Distribution::Modio
