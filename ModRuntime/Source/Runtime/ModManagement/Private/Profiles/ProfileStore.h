// Copyright (c) 2026 Nelaric Contributors
/** @file ProfileStore.h
 * @brief Owns ModManagement preferences and portable JSON contracts.
 */
#pragma once

#include "ModDistributionSettings.h"
#include "ModInstallation.h"
#include "ModProfileTypes.h"

/// Game-thread profile storage shared by startup and GameInstances.
namespace Mod::Management::Profiles
{
/// The complete preference file. Default always exists after loading.
struct FStore
{
	/// Profiles with unique case-insensitive labels.
	TArray<FModProfile> Profiles;

	/// Stored selection, preserved when the game turns profiles off.
	FString ActiveName;

	/// Nonempty after a read failure. Blocks overwriting unreadable data.
	FString ReadError;

	/** @brief Finds a profile using a case-insensitive label.
	 * @param Name Candidate label.
	 * @return Array index or INDEX_NONE.
	 */
	int32 Find(const FString& Name) const;

	/** @brief Resolves the game setting and the stored active name.
	 * @return Index of an existing profile, falling back to Default.
	 */
	int32 ActiveIndex() const;

	/** @brief Adds an inactive profile after validating its label.
	 * @param Profile Preferences already validated or built internally.
	 * @return Success or a conflict without modifying the store.
	 */
	FModManagementResult Add(FModProfile Profile);
};

/** @brief Gets persistent profile state, loading it on first use.
 * @return Process-owned game-thread storage.
 */
FStore& Store();

/** @brief Looks up a mod's explicit profile override.
 * @param Profile Source preferences.
 * @param Guid Identity to query.
 * @return Borrowed override, null for the profile default.
 */
const FModProfileEntry* FindEntry(const FModProfile& Profile, FGuid Guid);

/** @brief Gets an existing override or creates one with profile defaults.
 * @param Profile Editable copy of a profile.
 * @param Guid Validated mod identity.
 * @return Mutable entry until the next array mutation.
 */
FModProfileEntry& EditEntry(FModProfile& Profile, FGuid Guid);

/** @brief Replaces the on-disk store using a temporary file.
 * @param Updated Complete validated preferences.
 * @return Storage outcome. The caller publishes the copy on success.
 */
FModManagementResult WriteStore(const FStore& Updated);

/** @brief Serializes a profile document without any installation paths.
 * @param Profile Validated preferences.
 * @param OutJson Receives the document or an empty string.
 * @return Serialization outcome.
 */
FModManagementResult EncodeProfile(const FModProfile& Profile, FString& OutJson);

/** @brief Parses one untrusted profile document.
 * @param Json Input text.
 * @param OutProfile Receives preferences on success.
 * @return Schema, label, version and GUID validation outcome.
 */
FModManagementResult DecodeProfile(const FString& Json, FModProfile& OutProfile);

/** @brief Exports selected GUID releases with optional provider hints.
 * @param Name Active profile label.
 * @param Selected Resolved packages in dependency order.
 * @param OutJson Receives the pack manifest or an empty string.
 * @return Serialization outcome.
 */
FModManagementResult EncodePack(const FString& Name, const TArray<FModInstallation>& Selected, FString& OutJson);

/** @brief Converts a pack to an exact profile and collects missing items.
 * @param Json Untrusted pack document.
 * @param Installed Current inventory.
 * @param OutProfile Receives the complete pinned profile on success.
 * @param OutMissing Receives missing releases only for well-formed packs.
 * @return Input validation or availability outcome.
 */
FModManagementResult DecodePack(const FString& Json, const TArray<FModInstallation>& Installed, FModProfile& OutProfile,
                                TArray<FModPackItem>& OutMissing);
} // namespace Mod::Management::Profiles
