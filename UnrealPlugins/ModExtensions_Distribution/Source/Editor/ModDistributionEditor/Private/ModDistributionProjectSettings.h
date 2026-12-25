// Copyright (c) 2026 Nelaric Contributors
/** @file ModDistributionProjectSettings.h
 * @brief Project settings for providers and managed installations.
 */
#pragma once

#include "CoreMinimal.h"
#include "ModDistributionSettings.h"
#include "ModSettingsPage.h"
#include "ModDistributionProjectSettings.generated.h"

/// Editable configuration of one named distribution provider.
USTRUCT()
struct FModProjectProvider
{
	GENERATED_BODY()

	/// Name from EnabledProviders that identifies the INI section.
	UPROPERTY(VisibleAnywhere, Category = "Mod Provider", meta = (DisplayName = "Provider Instance"))
	FString InstanceName;

	/// Adapter name. Empty selects the instance name.
	UPROPERTY(EditAnywhere, Category = "Mod Provider",
	          meta = (DisplayName = "Provider Type",
	                  ToolTip = "Leave empty to use the instance name as the provider type."))
	FString Type;

	/// Allowed authentication method for this instance.
	UPROPERTY(EditAnywhere, Category = "Mod Provider", meta = (DisplayName = "Login Mode"))
	EModProviderLoginMode LoginMode = EModProviderLoginMode::Auto;

	/// Base service URL for the selected platform.
	UPROPERTY(EditAnywhere, Category = "Mod Provider", meta = (DisplayName = "Service URL"))
	FString BaseUrl;

	/// Game identifier assigned by the platform.
	UPROPERTY(EditAnywhere, Category = "Mod Provider", meta = (DisplayName = "Game ID"))
	FString GameId;

	/// HTTP publishing endpoint.
	UPROPERTY(EditAnywhere, Category = "Mod Provider", meta = (DisplayName = "Upload URL"))
	FString UploadUrl;

	/// Generated class path for a Blueprint provider.
	UPROPERTY(EditAnywhere, Category = "Mod Provider", meta = (DisplayName = "Blueprint Provider Class"))
	FString ProviderClass;

	/// Game domain used by the Nexus API.
	UPROPERTY(EditAnywhere, Category = "Mod Provider", meta = (DisplayName = "Nexus Game Domain"))
	FString GameDomain;

	/// Public mod.io API key packaged with the game.
	UPROPERTY(EditAnywhere, Category = "Mod Provider",
	          meta = (DisplayName = "mod.io API Key", PasswordField = true,
	                  ToolTip = "This value ships with the game. Do not enter a private token."))
	FString ApiKey;

	/// Portal identifier for mod.io.
	UPROPERTY(EditAnywhere, Category = "Mod Provider", meta = (DisplayName = "mod.io Portal"))
	FString Portal;

	/// Image used for mod.io publishing.
	UPROPERTY(EditAnywhere, Category = "Mod Provider", meta = (DisplayName = "mod.io Logo Path"))
	FString LogoPath;
};

/// Platform instances, cross-provider searches and subscriptions.
UCLASS(Transient, MinimalAPI, meta = (ModConfigSection = "ModDistribution"))
class UModDistributionProjectSettings final : public UModSettingsPage
{
	GENERATED_BODY()

public:
	/// Ordered provider instances. Each name has a settings section.
	UPROPERTY(EditAnywhere, Category = "Mod Provider Setup",
	          meta = (RebuildSections, ForceRebuildProperty = "Providers", DisplayName = "Enabled Providers",
	                  ToolTip = "Configure each name below. Removing a name keeps the saved settings."))
	TArray<FString> EnabledProviders;

	/// Empty selects the first enabled instance.
	UPROPERTY(EditAnywhere, Category = "Mod Provider Setup", meta = (DisplayName = "Default Provider"))
	FString DefaultProvider;

	/// Settings for each enabled instance in configuration order.
	UPROPERTY(EditAnywhere, EditFixedSize, Category = "Mod Provider Setup",
	          meta = (DisplayName = "Provider Settings", TitleProperty = "InstanceName", EditFixedOrder,
	                  NoResetToDefault))
	TArray<FModProjectProvider> Providers;

	/// Allow searching across configured providers.
	UPROPERTY(EditAnywhere, Category = "Mod Search", meta = (DisplayName = "Allow Cross-Platform Search"))
	bool bEnableCrossProviderSearch = true;

	/// Enable provider subscription operations.
	UPROPERTY(EditAnywhere, Category = "Mod Subscriptions", meta = (DisplayName = "Allow Subscriptions"))
	bool bEnableSubscriptions = true;

	/// Reconcile remote subscriptions automatically.
	UPROPERTY(EditAnywhere, Category = "Mod Subscriptions", meta = (DisplayName = "Sync Subscriptions"))
	bool bEnableSubscriptionSync = true;

private:
	/** @brief Rejects ambiguous or invalid INI section names.
	 * @return A validation message, empty for valid sections.
	 */
	FText ValidateSettings() const override;

	/// Creates a record for each unique enabled provider.
	void OnSettingsLoaded() override;

	/** @brief Supplies the INI section associated with each provider record.
	 * @param Visit Receives one mutable record at a time.
	 */
	void VisitSections(TFunctionRef<void(const FString&, const UStruct&, void*)> Visit) override;
};

/// Available sources of Mods and the installation policy shared by downloads.
UCLASS(Transient, MinimalAPI, meta = (ModConfigSection = "ModDistribution"))
class UModInstallationProjectSettings final : public UModSettingsPage
{
	GENERATED_BODY()

public:
	/// Enable remote provider operations.
	UPROPERTY(EditAnywhere, Category = "Mod Sources", meta = (DisplayName = "Enable Provider Downloads"))
	bool bEnablePlatformDownloads = false;

	/// Discover manually installed packages.
	UPROPERTY(EditAnywhere, Category = "Mod Sources", meta = (DisplayName = "Allow Manual Placement of Local Mods"))
	bool bEnableLocalModPlacement = true;

	/// Automatic follows the local placement policy.
	UPROPERTY(EditAnywhere, Category = "Mod Sources",
	          meta = (DisplayName = "Allow Mod Imports",
	                  ToolTip = "Automatic follows Allow Manual Placement of Local Mods."))
	EModSettingOverride EnableModImport = EModSettingOverride::Automatic;

	/// Install packages after successful downloads.
	UPROPERTY(EditAnywhere, Category = "Mod Installation Policy",
	          meta = (ModConfigSection = "ModManagement", DisplayName = "Install Automatically After Download"))
	bool bAutoInstallAfterDownload = true;

	/// Fetch missing dependencies during installation.
	UPROPERTY(EditAnywhere, Category = "Mod Installation Policy",
	          meta = (ModConfigSection = "ModManagement", DisplayName = "Download Dependencies Automatically"))
	bool bAutoDownloadDependencies = true;
};

/// Update checks and management of installed versions.
UCLASS(Transient, MinimalAPI, meta = (ModConfigSection = "ModManagement"))
class UModUpdatesProjectSettings final : public UModSettingsPage
{
	GENERATED_BODY()

public:
	/// Discover newer Mod releases.
	UPROPERTY(EditAnywhere, Category = "Mod Update Policy", meta = (DisplayName = "Check for Updates"))
	bool bEnableUpdateCheck = true;

	/// Automatically apply available updates.
	UPROPERTY(EditAnywhere, Category = "Mod Update Policy", meta = (DisplayName = "Update Automatically"))
	bool bEnableAutoUpdate = false;

	/// Allow management of installed versions.
	UPROPERTY(EditAnywhere, Category = "Mod Version Management", meta = (DisplayName = "Enable Version Management"))
	bool bEnableVersionManagement = true;
};

/// Player access to named configurations and Mod packs.
UCLASS(Transient, MinimalAPI, meta = (ModConfigSection = "ModManagement"))
class UModProfilesProjectSettings final : public UModSettingsPage
{
	GENERATED_BODY()

public:
	/// Allow switching named Mod profiles.
	UPROPERTY(EditAnywhere, Category = "Mod Profiles", meta = (DisplayName = "Enable Mod Profiles"))
	bool bEnableProfiles = true;

	/// Enable Mod pack operations.
	UPROPERTY(EditAnywhere, Category = "Mod Packs", meta = (DisplayName = "Enable Mod Packs"))
	bool bEnableModPacks = true;
};

/// Server requirements and sources for multiplayer synchronization.
UCLASS(Transient, MinimalAPI, meta = (ModConfigSection = "ModManagement"))
class UModMultiplayerProjectSettings final : public UModSettingsPage
{
	GENERATED_BODY()

public:
	/// Reconcile multiplayer Mod requirements.
	UPROPERTY(EditAnywhere, Category = "Mod Multiplayer", meta = (DisplayName = "Enable Multiplayer Synchronization"))
	bool bEnableMultiplayerSync = true;

	/// Local manifest path, absolute or relative to the project.
	UPROPERTY(EditAnywhere, Category = "Mod Server Settings", meta = (DisplayName = "Server Manifest Path"))
	FString ServerManifest;

	/// Additional server requirements in Guid,Version,Requirement form.
	UPROPERTY(EditAnywhere, Category = "Mod Server Settings", meta = (DisplayName = "Server Mod List"))
	TArray<FString> ServerMods;

	/// Provider names permitted for multiplayer synchronization.
	UPROPERTY(EditAnywhere, Category = "Mod Distribution Restrictions",
	          meta = (DisplayName = "Allowed Multiplayer Providers"))
	TArray<FString> MultiplayerAllowedProviders;
};
