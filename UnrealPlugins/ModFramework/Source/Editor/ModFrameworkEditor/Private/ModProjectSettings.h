// Copyright (c) 2026 Nelaric Contributors
/** @file ModProjectSettings.h
 * @brief Game project settings displayed in the Mod editor panel.
 */
#pragma once

#include "CoreMinimal.h"
#include "ModSettingsPage.h"
#include "ModProjectSettings.generated.h"

/// Controls SDK identity and the cook targets available to authors.
UCLASS(Transient, MinimalAPI, meta = (ModConfigSection = "ModSDK"))
class UModSDKProjectSettings final : public UModSettingsPage
{
	GENERATED_BODY()

public:
	/// Empty lets the SDK tools infer the plugin name.
	UPROPERTY(EditAnywhere, Category = "Mod SDK Identity",
	          meta = (DisplayName = "SDK Plugin Name",
	                  ToolTip = "Leave blank to infer. Use ASCII letters, digits or underscores. Start with a letter."))
	FString PluginName;

	/// Three numeric components. Empty uses the development version.
	UPROPERTY(
	    EditAnywhere, Category = "Mod SDK Identity",
	    meta = (DisplayName = "SDK Version",
	            ToolTip = "Example 1.0.0. Blank uses 0.0.0. Rebuild the host and regenerate the SDK after edits."))
	FString SDKVersion;

	/// Empty lets the host generator infer the native namespace.
	UPROPERTY(EditAnywhere, Category = "Mod SDK Identity",
	          meta = (DisplayName = "Native C++ Namespace",
	                  ToolTip = "Leave blank to infer. Rebuild the host and regenerate the SDK after edits."))
	FString NativeNamespace;

	/// Extra mobile cook flavors included in the author SDK.
	UPROPERTY(EditAnywhere, Category = "Mod Target Platforms",
	          meta = (DisplayName = "Mod Cook Targets",
	                  ToolTip = "Mobile targets for content-only Mods. After edits, rebuild the host and SDK."))
	TArray<FString> ModCookTargets;

private:
	/** @brief Checks the SDK identifiers and version before writing them.
	 * @return A validation message, empty for valid SDK settings.
	 */
	FText ValidateSettings() const override;
};

/// Choices offered to games when declaring exported APIs and events.
UCLASS(Transient, MinimalAPI, meta = (ModConfigSection = "ModExportMetadata"))
class UModExportProjectSettings final : public UModSettingsPage
{
	GENERATED_BODY()

public:
	/// Available scope identifiers for API exports.
	UPROPERTY(EditAnywhere, Category = "Mod API", meta = (DisplayName = "API Scopes"))
	TArray<FString> APIScopes;

	/// Available thread policies for API exports.
	UPROPERTY(EditAnywhere, Category = "Mod API", meta = (DisplayName = "API Threads"))
	TArray<FString> APIThreads;

	/// Game-defined permission identifiers for API exports.
	UPROPERTY(EditAnywhere, Category = "Mod API", meta = (DisplayName = "API Permissions"))
	TArray<FString> APIPermissions;

	/// Available source scopes for event exports.
	UPROPERTY(EditAnywhere, Category = "Mod Events", meta = (DisplayName = "Event Source Scopes"))
	TArray<FString> EventSourceScopes;

	/// Available event delivery policies.
	UPROPERTY(EditAnywhere, Category = "Mod Events", meta = (DisplayName = "Event Publishing Rules"))
	TArray<FString> EventPublishRules;

private:
	/// Resolves built-in export lists when no explicit value was supplied.
	void OnSettingsLoaded() override;
};

/// Project policy for loading local Mods and preparing a World.
UCLASS(Transient, MinimalAPI, meta = (ModConfigSection = "ModLoader"))
class UModLoaderProjectSettings final : public UModSettingsPage
{
	GENERATED_BODY()

public:
	/// Discover local packages when the loader starts.
	UPROPERTY(EditAnywhere, Category = "Mod Startup", meta = (DisplayName = "Load Mods at Startup"))
	bool bLoadAtStartup = true;

	/// Select every eligible package during the built-in startup scan.
	UPROPERTY(EditAnywhere, Category = "Mod Startup", meta = (DisplayName = "Enable All Mods by Default"))
	bool bEnableAllMods = true;

	/// Start the default extension session at world startup.
	UPROPERTY(EditAnywhere, Category = "Mod Startup", meta = (DisplayName = "Prepare World Automatically"))
	bool bPrepareWorldAtStartup = true;

	/// Watch the local directory for new packages.
	UPROPERTY(EditAnywhere, Category = "Mod Folder Monitoring", meta = (DisplayName = "Watch Mod Folder"))
	bool bWatchForChanges = true;

	/// Archive and cache preparation budget in seconds.
	UPROPERTY(EditAnywhere, Category = "Mod Loading Policy",
	          meta = (DisplayName = "Load Preparation Timeout (Seconds)", ClampMin = "1", ClampMax = "3600"))
	float PreparationTimeoutSeconds = 120.0f;
};

/// Experiments share a page but keep their own configuration sections.
UCLASS(Transient, MinimalAPI, meta = (ModConfigSection = "ModSDK"))
class UModExperimentalProjectSettings final : public UModSettingsPage
{
	GENERATED_BODY()

public:
	/// Fix the portable content mode when generating the author SDK.
	UPROPERTY(EditAnywhere, Category = "Mod SDK Generation",
	          meta = (DisplayName = "Enable Cross-Platform Mods",
	                  ToolTip = "Include source assets in portable packages. Regenerate the SDK after edits."))
	bool bEnableCrossPlatformMod = false;

private:
	/// Refreshes contributions from loaded extensions when this page is selected.
	void OnSettingsLoaded() override;
};
