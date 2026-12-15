// Copyright (c) 2026 Nelaric Contributors
/** @file WorkshopCatalog.h
 * @brief Private Workshop format and query rules for ModDistributionSteam.
 * @details Call these functions on the game thread with the host client.
 */
#pragma once

#include "ModProvider.h"

THIRD_PARTY_INCLUDES_START
#include "steam/steam_api.h"
THIRD_PARTY_INCLUDES_END

namespace Mod::Distribution::Steam
{
/** @brief Opens a search or exact GUID lookup for the active application.
 * @param UGC Borrowed Steam client interface.
 * @param AppId Running Steam application.
 * @param Request Search filters or an operation with a known GUID.
 * @param Page One-based Steam page.
 * @return Owned query handle, or an invalid handle on filter failure.
 */
UGCQueryHandle_t OpenCatalogQuery(ISteamUGC& UGC, AppId_t AppId, const FModProviderRequest& Request, uint32 Page);

/** @brief Opens a page of the active user's subscribed UMF items.
 * @param UGC Borrowed Steam client interface.
 * @param AppId Running Steam application.
 * @param User Active Steam identity.
 * @param Page One-based Steam page.
 * @return Owned query handle, or an invalid handle on filter failure.
 */
UGCQueryHandle_t OpenSubscriptions(ISteamUGC& UGC, AppId_t AppId, CSteamID User, uint32 Page);

/** @brief Reads one successful Workshop result and its developer metadata.
 * @param UGC Borrowed Steam client interface.
 * @param Query Completed query with metadata enabled.
 * @param Index Zero-based result position.
 * @param Details Details for this position and the expected application.
 * @param Out Fresh listing with its provider instance already filled in.
 * @return False for incompatible or malformed items. Discard partial output.
 */
bool ReadListing(ISteamUGC& UGC, UGCQueryHandle_t Query, uint32 Index, const SteamUGCDetails_t& Details,
                 FModListing& Out);

/// Validated author input retained from preflight through the Steam update.
struct FPublication
{
	/// Serialized developer metadata, bounded in UTF-8 bytes.
	FString Metadata;

	/// Unset preserves an existing item's visibility.
	TOptional<ERemoteStoragePublishedFileVisibility> Visibility;
};

/** @brief Normalizes author input before creating any Workshop item.
 * @param Request In/out publication with the caller's archive and identity.
 * @param Out Metadata and visibility ready to submit on success.
 * @return False for missing identity, invalid fields or Steam size limits.
 */
bool PreparePublication(FModProviderRequest& Request, FPublication& Out);

/** @brief Configures a new or existing item before submission.
 * @param UGC Borrowed Steam client interface.
 * @param Update Valid handle from StartItemUpdate.
 * @param Request Normalized request from PreparePublication.
 * @param Publication Corresponding validated metadata.
 * @param Folder Exclusive directory containing the staged archive.
 * @return False if Steam rejected an edit. Do not submit that handle.
 */
bool ApplyPublication(ISteamUGC& UGC, UGCUpdateHandle_t Update, const FModProviderRequest& Request,
                      const FPublication& Publication, const FString& Folder);
} // namespace Mod::Distribution::Steam
