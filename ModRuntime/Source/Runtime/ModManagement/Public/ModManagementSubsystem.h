// Copyright (c) 2026 Nelaric Contributors
/** @file ModManagementSubsystem.h
 * @brief Exposes ModManagement operations per GameInstance.
 */
#pragma once

#include "ModInstallation.h"
#include "ModProfileTypes.h"
#include "Subsystems/GameInstanceSubsystem.h"

#include "ModManagementSubsystem.generated.h"

class UModImportTask;

/// Signals a fresh installation snapshot on the game thread.
DECLARE_DYNAMIC_MULTICAST_DELEGATE(FModInstallationListChanged);

/// Signals a change to saved profiles or the active profile name.
DECLARE_DYNAMIC_MULTICAST_DELEGATE(FModProfilesChanged);

/// Reports the latest activation outcome after the loader returns.
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FModActivationChanged, const FModManagementResult&, Result);

/** @brief Manages the shared package selection from one GameInstance.
 * @details Call on the game thread between Initialize and Deinitialize.
 * Changes reject reentry and may perform synchronous disk and loader
 * operations. Profile mutations validate before saving. A runtime error
 * or pending restart leaves the saved selection available for retry.
 * @note Legacy packages participate in resolution under the host policy.
 * GUID operations and portable manifests only address GUID packages.
 */
UCLASS(MinimalAPI, BlueprintType)
class UModManagementSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	/** @brief Starts one local import without requiring credentials or a
	 * provider.
	 * @param ModPath Physical path, Android content URI or retained Apple
	 * document reference.
	 * @return Live task. Bind its delegates before the next game-thread tick.
	 * @pre Call on the game thread while the GameInstance is active.
	 * @details The Blueprint Import Mod node activates its own task directly.
	 */
	MODMANAGEMENT_API UModImportTask* ImportMod(const FString& ModPath);

	/// Broadcast after discovery, import, download or removal.
	UPROPERTY(BlueprintAssignable, Category = "Mods")
	FModInstallationListChanged OnInstallationsChanged;

	/// Broadcast after profile changes are persisted.
	UPROPERTY(BlueprintAssignable, Category = "Mods")
	FModProfilesChanged OnProfilesChanged;

	/// Broadcast after a shared activation attempt, including deferral.
	UPROPERTY(BlueprintAssignable, Category = "Mods")
	FModActivationChanged OnActivationChanged;

	/** @brief Queries the installation service.
	 * @return All discovered versions, including disabled packages.
	 */
	UFUNCTION(BlueprintPure, Category = "Mods")
	MODMANAGEMENT_API TArray<FModInstallation> GetInstalledMods() const;

	/** @brief Queries the current dependency plan.
	 * @return Desired installations in order, empty on resolution failure.
	 */
	UFUNCTION(BlueprintPure, Category = "Mods")
	MODMANAGEMENT_API TArray<FModInstallation> GetSelectedMods() const;

	/** @brief Compares a profile preference with the loader's live state.
	 * @param Guid Mod identity to query.
	 * @return State snapshot, empty for an invalid GUID.
	 */
	UFUNCTION(BlueprintPure, Category = "Mods")
	MODMANAGEMENT_API FModRuntimeState GetModState(FGuid Guid) const;

	/** @brief Samples the shared portable asset preparation batch.
	 * @param Completed Archives built or restored from cache.
	 * @param Total Selected portable archives. Zero when idle.
	 * @return True until final validation and mount complete.
	 * @details Use OnActivationChanged for the terminal profile result.
	 */
	UFUNCTION(BlueprintPure, Category = "Mods")
	MODMANAGEMENT_API bool GetContentPreparationProgress(int32& Completed, int32& Total) const;

	/** @brief Gets the last startup or live application result.
	 * @return Busy during preparation, otherwise the last shared outcome.
	 */
	UFUNCTION(BlueprintPure, Category = "Mods")
	MODMANAGEMENT_API FModManagementResult GetLastActivationResult() const;

	/** @brief Queries the loader and any deferred management changes.
	 * @return True when a new session or process restart is needed.
	 */
	UFUNCTION(BlueprintPure, Category = "Mods")
	MODMANAGEMENT_API bool IsRestartRequired() const;

	/** @brief Sets a single preference through SetModsEnabled.
	 * @param Guid Installed identity to change.
	 * @param bEnabled Desired state.
	 * @return The batch validation, persistence or activation result.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mods")
	MODMANAGEMENT_API FModManagementResult SetModEnabled(FGuid Guid, bool bEnabled);

	/** @brief Validates and saves all preferences as a single change.
	 * @param Guids Installed identities to change together.
	 * @param bEnabled Desired state for every identity.
	 * @return Activation result or rejection without a partial edit.
	 * @validation Resolves the entire graph before saving any changes.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mods")
	MODMANAGEMENT_API FModManagementResult SetModsEnabled(const TArray<FGuid>& Guids, bool bEnabled);

	/** @brief Removes one managed installation after dependency checks.
	 * @param Guid Installed identity.
	 * @param Version Exact installed version to remove.
	 * @return Rejection, removal failure or the new activation outcome.
	 * @validation Protects locks and required dependencies. The installation
	 * service owns the filesystem transaction.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mods")
	MODMANAGEMENT_API FModManagementResult UninstallMod(FGuid Guid, const FString& Version);

	/** @brief Requests an exact installed version in the active profile.
	 * @param Guid Installed identity to lock.
	 * @param Version Required installed version.
	 * @return Validation, persistence or activation outcome.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mods|Versions")
	MODMANAGEMENT_API FModManagementResult PinVersion(FGuid Guid, const FString& Version);

	/** @brief Returns to automatic compatible version selection.
	 * @param Guid Identity whose lock should be cleared.
	 * @return Validation, persistence or activation outcome.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mods|Versions")
	MODMANAGEMENT_API FModManagementResult UnpinVersion(FGuid Guid);

	/** @brief Pins the newest compatible version below the selected one.
	 * @param Guid Active identity with another installed version.
	 * @return Rejection if none qualifies, otherwise the change outcome.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mods|Versions")
	MODMANAGEMENT_API FModManagementResult RollbackVersion(FGuid Guid);

	/** @brief Lists visible saved profiles.
	 * @return Profile copies, limited to Default when profiles are off.
	 */
	UFUNCTION(BlueprintPure, Category = "Mods|Profiles")
	MODMANAGEMENT_API TArray<FModProfile> GetProfiles() const;

	/** @brief Gets the effective active profile.
	 * @return Its persisted label or Default when profiles are disabled.
	 */
	UFUNCTION(BlueprintPure, Category = "Mods|Profiles")
	MODMANAGEMENT_API FString GetActiveProfileName() const;

	/** @brief Saves a new inactive profile with no GUIDs enabled.
	 * @param Name Unique label of up to 64 characters.
	 * @return Storage or name validation result.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mods|Profiles")
	MODMANAGEMENT_API FModManagementResult CreateProfile(const FString& Name);

	/** @brief Copies all preferences without changing the active profile.
	 * @param Source Existing profile name.
	 * @param Name New unique label.
	 * @return Lookup, validation or persistence outcome.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mods|Profiles")
	MODMANAGEMENT_API FModManagementResult CloneProfile(const FString& Source, const FString& Name);

	/** @brief Removes a saved, inactive profile without deleting any installed
	 * package.
	 * @param Name A profile other than Default or the current selection.
	 * @return The persistence result, or a conflict when the named profile is
	 * protected.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mods|Profiles")
	MODMANAGEMENT_API FModManagementResult DeleteProfile(const FString& Name);

	/** @brief Ranks otherwise independent packages in the active profile.
	 * @param OrderedGuids Preferred order, earliest first. Empty restores
	 * deterministic GUID order.
	 * @return The activation result. Dependencies always take precedence over
	 * preferences.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mods|Profiles")
	MODMANAGEMENT_API FModManagementResult SetLoadOrder(const TArray<FGuid>& OrderedGuids);

	/** @brief Saves game-defined text for this Mod in the active profile.
	 * @param Guid Persistent Mod identity.
	 * @param Settings Opaque text, up to 64 Ki characters. Never include
	 * account credentials.
	 * @return The persistence outcome. Installed files are unaffected.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mods|Profiles")
	MODMANAGEMENT_API FModManagementResult SetModSettings(FGuid Guid, const FString& Settings);

	/** @brief Returns the current profile's saved settings, or empty when the
	 * Mod has no settings.
	 * @param Guid Persistent identity assigned by the Mod author.
	 */
	UFUNCTION(BlueprintPure, Category = "Mods|Profiles")
	MODMANAGEMENT_API FString GetModSettings(FGuid Guid) const;

	/** @brief Checks dependencies and host constraints without mounting.
	 * @param Name Existing profile name.
	 * @return Success for a resolvable plan or a diagnostic.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mods|Profiles")
	MODMANAGEMENT_API FModManagementResult ValidateProfile(const FString& Name) const;

	/** @brief Resolves a saved profile, persists it and requests activation.
	 * @param Name Existing profile name.
	 * @return Rejection before saving or the live activation outcome.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mods|Profiles")
	MODMANAGEMENT_API FModManagementResult SwitchProfile(const FString& Name);

	/** @brief Retries the active plan after a session has drained.
	 * @return Resolution and activation outcome. Never forces World teardown.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mods")
	MODMANAGEMENT_API FModManagementResult ApplyChanges();

	/** @brief Serializes preferences without installation paths.
	 * @param Name Existing profile name.
	 * @param OutJson Receives the portable document, empty on failure.
	 * @return Lookup or serialization outcome.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mods|Profiles")
	MODMANAGEMENT_API FModManagementResult ExportProfile(const FString& Name, FString& OutJson) const;

	/** @brief Validates a portable document and saves an inactive profile.
	 * @param Json Profile document returned by ExportProfile.
	 * @param Name Unique new label, empty to keep the document label.
	 * @return Parse, validation or persistence outcome.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mods|Profiles")
	MODMANAGEMENT_API FModManagementResult ImportProfile(const FString& Json, const FString& Name);

	/** @brief Captures the active plan as an exact, portable manifest.
	 * @param OutJson Receives the pack document, empty on failure.
	 * @return Resolution or serialization outcome.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mods|Packs")
	MODMANAGEMENT_API FModManagementResult ExportModPack(FString& OutJson) const;

	/** @brief Validates a pack and activates it as a new pinned profile.
	 * @param Json Portable pack manifest returned by ExportModPack.
	 * @param Name Unique profile label, empty to keep the pack label.
	 * @param OutMissing Receives missing releases for separate acquisition.
	 * @return Missing versions or invalid plans prevent profile creation.
	 * Otherwise reports persistence or activation outcome.
	 * @validation Provider hints never authorize installation or loading.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mods|Packs")
	MODMANAGEMENT_API FModManagementResult ImportModPack(const FString& Json, const FString& Name,
	                                                     TArray<FModPackItem>& OutMissing);

public:
	/** @brief Connects this instance to shared installation and loader events.
	 * @param Collection Owning GameInstance subsystem collection.
	 */
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;

	/// Detaches this instance without tearing down other GameInstances.
	virtual void Deinitialize() override;
};
