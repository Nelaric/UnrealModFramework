// Copyright (c) 2026 Nelaric Contributors
/** @file ModDistributionSettings.h
 * @brief Read-only snapshots of game distribution policy and provider
 * configuration.
 * @details No login credentials are read from or written to configuration.
 */
#pragma once

#include "CoreMinimal.h"
#include "ModDistributionSettings.generated.h"

/// Which credentials a provider may use when resolving a request.
UENUM(BlueprintType)
enum class EModProviderLoginMode : uint8
{
	/** @brief Prefer game credentials and allow the adapter to try an existing
	 * platform session.
	 */
	Auto,
	/// Require a session explicitly established by the game or user.
	Explicit,
	/// Never present credentials or attempt platform login.
	Anonymous
};

/** @brief Feature switches from the ModDistribution and ModManagement
 * sections of the GameMod configuration hierarchy.
 */
USTRUCT(BlueprintType)
struct MODDISTRIBUTION_API FModDistributionSettings
{
	GENERATED_BODY()

	/** @brief Configured provider instances in order, independent of the master
	 * switch and adapter registration.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Mod Distribution")
	TArray<FName> EnabledProviders;

	/** @brief Name used for an empty provider argument. Defaults to the first
	 * configured instance.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Mod Distribution")
	FName DefaultProvider;

	/** @brief Master switch for remote operations. Local placement and import
	 * have independent policies.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Mod Distribution")
	bool bEnablePlatformDownloads = false;

	/// Allow the game to discover manually placed packages.
	UPROPERTY(BlueprintReadOnly, Category = "Mod Distribution")
	bool bEnableLocalModPlacement = true;

	/// Allow local imports. Defaults to the effective local placement switch.
	UPROPERTY(BlueprintReadOnly, Category = "Mod Distribution")
	bool bEnableModImport = true;

	/// Allow the host to fan a search out to multiple providers.
	UPROPERTY(BlueprintReadOnly, Category = "Mod Distribution")
	bool bEnableCrossProviderSearch = true;

	/// Allow subscribe, unsubscribe and subscription listing.
	UPROPERTY(BlueprintReadOnly, Category = "Mod Distribution")
	bool bEnableSubscriptions = true;

	/// Allow automatic reconciliation of remote subscriptions.
	UPROPERTY(BlueprintReadOnly, Category = "Mod Distribution")
	bool bEnableSubscriptionSync = true;

	/// Install completed downloads automatically.
	UPROPERTY(BlueprintReadOnly, Category = "Mod Distribution")
	bool bAutoInstallAfterDownload = true;

	/// Fetch missing dependencies during installation.
	UPROPERTY(BlueprintReadOnly, Category = "Mod Distribution")
	bool bAutoDownloadDependencies = true;

	/// Allow update discovery for installed releases.
	UPROPERTY(BlueprintReadOnly, Category = "Mod Distribution")
	bool bEnableUpdateCheck = true;

	/// Allow management of installed versions.
	UPROPERTY(BlueprintReadOnly, Category = "Mod Distribution")
	bool bEnableVersionManagement = true;

	/// Allow selection of named mod profiles.
	UPROPERTY(BlueprintReadOnly, Category = "Mod Distribution")
	bool bEnableProfiles = true;

	/// Allow mod pack operations.
	UPROPERTY(BlueprintReadOnly, Category = "Mod Distribution")
	bool bEnableModPacks = true;

	/// Allow reconciliation of multiplayer mod sets.
	UPROPERTY(BlueprintReadOnly, Category = "Mod Distribution")
	bool bEnableMultiplayerSync = true;

	/// Automatically apply available updates.
	UPROPERTY(BlueprintReadOnly, Category = "Mod Distribution")
	bool bEnableAutoUpdate = false;
};

/** @brief Public routing configuration for one provider instance. Additional
 * keys remain in Section.
 */
USTRUCT(BlueprintType)
struct MODDISTRIBUTION_API FModProviderSettings
{
	GENERATED_BODY()

	/// Name in EnabledProviders.
	UPROPERTY(BlueprintReadOnly, Category = "Mod Distribution")
	FName Provider;

	/// Factory registration name, defaulting to the instance name.
	UPROPERTY(BlueprintReadOnly, Category = "Mod Distribution")
	FName Type;

	/// Complete GameMod section name, including the instance suffix.
	UPROPERTY(BlueprintReadOnly, Category = "Mod Distribution")
	FString Section;

	/// Authorization policy enforced before dispatch.
	UPROPERTY(BlueprintReadOnly, Category = "Mod Distribution")
	EModProviderLoginMode LoginMode = EModProviderLoginMode::Auto;

	/// Service endpoint, if configured.
	UPROPERTY(BlueprintReadOnly, Category = "Mod Distribution")
	FString BaseUrl;

	/// Provider-specific game identifier, if configured.
	UPROPERTY(BlueprintReadOnly, Category = "Mod Distribution")
	FString GameId;
};

/** @brief Game-thread policy queries shared by adapters and higher-level
 * distribution workflows.
 */
namespace Mod::Distribution
{
/** @brief Reads current settings. Absent keys retain the documented
 * defaults.
 * @return Current distribution and management policy.
 */
MODDISTRIBUTION_API FModDistributionSettings GetSettings();

/** @brief Reads the configuration of an enabled instance. None selects
 * DefaultProvider.
 * @validation Checks the master switch, instance membership, factory name
 * and login mode.
 * @failure Returns false and clears OutSettings for disabled or invalid
 * routes.
 * @param OutSettings Receives the resolved instance configuration.
 * @param Provider Configured distribution instance name.
 */
MODDISTRIBUTION_API bool GetProviderSettings(FName Provider, FModProviderSettings& OutSettings);
} // namespace Mod::Distribution
