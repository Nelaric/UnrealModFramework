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
	UPROPERTY(VisibleAnywhere, Category = Provider, meta = (DisplayName = "平台实例"))
	FString InstanceName;

	/// Adapter name. Empty selects the instance name.
	UPROPERTY(EditAnywhere, Category = Provider,
	          meta = (DisplayName = "平台类型", ToolTip = "留空时使用平台实例名作为类型。"))
	FString Type;

	/// Allowed authentication method for this instance.
	UPROPERTY(EditAnywhere, Category = Provider, meta = (DisplayName = "登录模式"))
	EModProviderLoginMode LoginMode = EModProviderLoginMode::Auto;

	/// Base service URL for the selected platform.
	UPROPERTY(EditAnywhere, Category = Provider, meta = (DisplayName = "服务地址"))
	FString BaseUrl;

	/// Game identifier assigned by the platform.
	UPROPERTY(EditAnywhere, Category = Provider, meta = (DisplayName = "游戏 ID"))
	FString GameId;

	/// HTTP publishing endpoint.
	UPROPERTY(EditAnywhere, Category = Provider, meta = (DisplayName = "上传地址"))
	FString UploadUrl;

	/// Generated class path for a Blueprint provider.
	UPROPERTY(EditAnywhere, Category = Provider, meta = (DisplayName = "蓝图提供者类"))
	FString ProviderClass;

	/// Game domain used by the Nexus API.
	UPROPERTY(EditAnywhere, Category = Provider, meta = (DisplayName = "Nexus 游戏域名"))
	FString GameDomain;

	/// Public mod.io API key packaged with the game.
	UPROPERTY(EditAnywhere, Category = Provider,
	          meta = (DisplayName = "mod.io API Key", PasswordField = true,
	                  ToolTip = "此值会随游戏分发，请勿填写私人令牌。"))
	FString ApiKey;

	/// Portal identifier for mod.io.
	UPROPERTY(EditAnywhere, Category = Provider, meta = (DisplayName = "mod.io 门户"))
	FString Portal;

	/// Image used for mod.io publishing.
	UPROPERTY(EditAnywhere, Category = Provider, meta = (DisplayName = "mod.io Logo 路径"))
	FString LogoPath;
};

/// Platform instances, cross-provider searches and subscriptions.
UCLASS(Transient, MinimalAPI, meta = (ModConfigSection = "ModDistribution"))
class UModDistributionProjectSettings final : public UModSettingsPage
{
	GENERATED_BODY()

public:
	/// Ordered provider instances. Each name has a settings section.
	UPROPERTY(EditAnywhere, Category = "平台配置",
	          meta = (RebuildSections, ForceRebuildProperty = "Providers", DisplayName = "启用的分发平台",
	                  ToolTip = "添加实例名称后，在下方的平台实例设置中填写参数。移除实例时保留原有配置。"))
	TArray<FString> EnabledProviders;

	/// Empty selects the first enabled instance.
	UPROPERTY(EditAnywhere, Category = "平台配置", meta = (DisplayName = "默认分发平台"))
	FString DefaultProvider;

	/// Settings for each enabled instance in configuration order.
	UPROPERTY(EditAnywhere, EditFixedSize, Category = "平台配置",
	          meta = (DisplayName = "平台实例设置", TitleProperty = "InstanceName", EditFixedOrder, NoResetToDefault))
	TArray<FModProjectProvider> Providers;

	/// Allow searching across configured providers.
	UPROPERTY(EditAnywhere, Category = "搜索", meta = (DisplayName = "允许跨平台搜索"))
	bool bEnableCrossProviderSearch = true;

	/// Enable provider subscription operations.
	UPROPERTY(EditAnywhere, Category = "订阅", meta = (DisplayName = "允许订阅"))
	bool bEnableSubscriptions = true;

	/// Reconcile remote subscriptions automatically.
	UPROPERTY(EditAnywhere, Category = "订阅", meta = (DisplayName = "同步订阅"))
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
	UPROPERTY(EditAnywhere, Category = "获取渠道", meta = (DisplayName = "启用平台下载"))
	bool bEnablePlatformDownloads = false;

	/// Discover manually installed packages.
	UPROPERTY(EditAnywhere, Category = "获取渠道", meta = (DisplayName = "允许手动放置本地 Mod"))
	bool bEnableLocalModPlacement = true;

	/// Automatic follows the local placement policy.
	UPROPERTY(EditAnywhere, Category = "获取渠道",
	          meta = (DisplayName = "允许导入 Mod", ToolTip = "自动模式下跟随“允许手动放置本地 Mod”。"))
	EModSettingOverride EnableModImport = EModSettingOverride::Automatic;

	/// Install packages after successful downloads.
	UPROPERTY(EditAnywhere, Category = "安装策略",
	          meta = (ModConfigSection = "ModManagement", DisplayName = "下载后自动安装"))
	bool bAutoInstallAfterDownload = true;

	/// Fetch missing dependencies during installation.
	UPROPERTY(EditAnywhere, Category = "安装策略",
	          meta = (ModConfigSection = "ModManagement", DisplayName = "自动下载依赖"))
	bool bAutoDownloadDependencies = true;
};

/// Update checks and management of installed versions.
UCLASS(Transient, MinimalAPI, meta = (ModConfigSection = "ModManagement"))
class UModUpdatesProjectSettings final : public UModSettingsPage
{
	GENERATED_BODY()

public:
	/// Discover newer Mod releases.
	UPROPERTY(EditAnywhere, Category = "更新策略", meta = (DisplayName = "检查更新"))
	bool bEnableUpdateCheck = true;

	/// Automatically apply available updates.
	UPROPERTY(EditAnywhere, Category = "更新策略", meta = (DisplayName = "自动更新"))
	bool bEnableAutoUpdate = false;

	/// Allow management of installed versions.
	UPROPERTY(EditAnywhere, Category = "版本管理", meta = (DisplayName = "启用版本管理"))
	bool bEnableVersionManagement = true;
};

/// Player access to named configurations and Mod packs.
UCLASS(Transient, MinimalAPI, meta = (ModConfigSection = "ModManagement"))
class UModProfilesProjectSettings final : public UModSettingsPage
{
	GENERATED_BODY()

public:
	/// Allow switching named Mod profiles.
	UPROPERTY(EditAnywhere, Category = "配置方案", meta = (DisplayName = "启用 Mod 配置方案"))
	bool bEnableProfiles = true;

	/// Enable Mod pack operations.
	UPROPERTY(EditAnywhere, Category = "整合包", meta = (DisplayName = "启用 Mod 整合包"))
	bool bEnableModPacks = true;
};

/// Server requirements and sources for multiplayer synchronization.
UCLASS(Transient, MinimalAPI, meta = (ModConfigSection = "ModManagement"))
class UModMultiplayerProjectSettings final : public UModSettingsPage
{
	GENERATED_BODY()

public:
	/// Reconcile multiplayer Mod requirements.
	UPROPERTY(EditAnywhere, Category = "常规", meta = (DisplayName = "启用联机同步"))
	bool bEnableMultiplayerSync = true;

	/// Local manifest path, absolute or relative to the project.
	UPROPERTY(EditAnywhere, Category = "服务器配置", meta = (DisplayName = "服务器清单路径"))
	FString ServerManifest;

	/// Additional server requirements in Guid,Version,Requirement form.
	UPROPERTY(EditAnywhere, Category = "服务器配置", meta = (DisplayName = "服务器 Mod 列表"))
	TArray<FString> ServerMods;

	/// Provider names permitted for multiplayer synchronization.
	UPROPERTY(EditAnywhere, Category = "分发限制", meta = (DisplayName = "联机允许的分发平台"))
	TArray<FString> MultiplayerAllowedProviders;
};
