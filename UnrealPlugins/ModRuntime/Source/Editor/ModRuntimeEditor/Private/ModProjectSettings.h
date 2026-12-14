// Copyright (c) 2026 Nelaric Contributors
/** @file ModProjectSettings.h
 * @brief Game project settings displayed in the Mod editor panel.
 */
#pragma once

#include "CoreMinimal.h"
#include "ModDistributionSettings.h"
#include "ModProjectSettings.generated.h"

/// An omitted key inherits its value from another Mod policy.
UENUM()
enum class EModSettingOverride : uint8
{
	/// Use the runtime default for this setting.
	Automatic UMETA(DisplayName = "自动"),
	/// Write an explicit true value.
	Enabled UMETA(DisplayName = "启用"),
	/// Write an explicit false value.
	Disabled UMETA(DisplayName = "禁用")
};

/// Editable configuration of one named distribution provider.
USTRUCT()
struct FModProjectProvider
{
	GENERATED_BODY()

	/// Name from EnabledProviders that identifies the INI section.
	UPROPERTY(VisibleAnywhere, Category = Provider, meta = (DisplayName = "平台实例"))
	FString InstanceName;

	/// Adapter name. Empty selects the instance name.
	UPROPERTY(EditAnywhere, Category = Provider, meta = (DisplayName = "平台类型"))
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

/** @brief Editor view of the project's DefaultGameMod.ini sections.
 * @details The section names match the property categories. The settings
 * module delegates persistence here to preserve the existing INI layout.
 */
UCLASS(Transient)
class UModProjectSettings final : public UObject
{
	GENERATED_BODY()

public:
	/** @brief Reads the project file and refreshes the provider list.
	 * @pre Called on the game thread after configuration initialization.
	 * @failure Reports unreadable files without overwriting them.
	 */
	void LoadSettings();

	/** @brief Saves edited fields and reloads the GameMod hierarchy.
	 * @validation Checks SDK names, version and provider section names.
	 * @failure Reports invalid edits or I/O errors and restores the view.
	 * @return True if the changes were committed or nothing changed.
	 */
	bool SaveSettings();

	/// Empty lets the SDK tools infer the plugin name.
	UPROPERTY(EditAnywhere, Category = ModSDK,
	          meta = (DisplayName = "SDK 插件名称",
	                  ToolTip = "留空自动推导插件名。名称须以英文字母开头，仅含字母、数字和下划线。"))
	FString PluginName;

	/// Three numeric components. Empty uses the development version.
	UPROPERTY(EditAnywhere, Category = ModSDK,
	          meta = (DisplayName = "SDK 版本",
	                  ToolTip = "示例 1.0.0。留空使用开发版本 0.0.0。修改后需重新构建宿主并生成 SDK。"))
	FString SDKVersion;

	/// Empty lets the host generator infer the native namespace.
	UPROPERTY(EditAnywhere, Category = ModSDK,
	          meta = (DisplayName = "原生 C++ 命名空间", ToolTip = "留空自动推导。修改后需重新构建宿主并生成 SDK。"))
	FString NativeNamespace;

	/// Discover local packages when the loader starts.
	UPROPERTY(EditAnywhere, Category = ModLoader, meta = (DisplayName = "启动时加载 Mod"))
	bool bLoadAtStartup = true;

	/// Watch the local directory for new packages.
	UPROPERTY(EditAnywhere, Category = ModLoader, meta = (DisplayName = "监听 Mod 目录"))
	bool bWatchForChanges = true;

	/// Start the default extension session at world startup.
	UPROPERTY(EditAnywhere, Category = ModLoader, meta = (DisplayName = "自动准备 World"))
	bool bPrepareWorldAtStartup = true;

	/// Select every eligible package when the enabled list is empty.
	UPROPERTY(EditAnywhere, Category = ModLoader, meta = (DisplayName = "默认启用全部 Mod"))
	bool bEnableAllMods = true;

	/// Explicit Mod IDs that take precedence over the default selection.
	UPROPERTY(EditAnywhere, Category = ModLoader, meta = (DisplayName = "启用的 Mod"))
	TArray<FString> EnabledMods;

	/// Mod IDs whose absence blocks preparation.
	UPROPERTY(EditAnywhere, Category = ModLoader, meta = (DisplayName = "必需的 Mod"))
	TArray<FString> RequiredMods;

	/// Legacy Mod ID and archive digest pairs.
	UPROPERTY(EditAnywhere, Category = ModLoader,
	          meta = (DisplayName = "固定归档", ToolTip = "每项格式为 ModId=归档 SHA-256。"))
	TArray<FString> PinnedArchives;

	/// Mod GUID and exact version pairs.
	UPROPERTY(EditAnywhere, Category = ModLoader,
	          meta = (DisplayName = "固定版本", ToolTip = "每项格式为 ModId=版本号。"))
	TArray<FString> PinnedVersions;

	/// Approved SHA-256 digests for legacy packages.
	UPROPERTY(EditAnywhere, Category = ModLoader, meta = (DisplayName = "受信任的归档 SHA-256"))
	TArray<FString> TrustedPackageSha256;

	/// Automatic enforces the allowlist only when it has entries.
	UPROPERTY(EditAnywhere, Category = ModLoader,
	          meta = (DisplayName = "强制执行归档许可名单", ToolTip = "自动模式下，仅在许可名单非空时执行检查。"))
	EModSettingOverride EnforcePackageAllowlist = EModSettingOverride::Automatic;

	/// Archive and cache preparation budget in seconds.
	UPROPERTY(EditAnywhere, Category = ModLoader,
	          meta = (DisplayName = "加载准备超时（秒）", ClampMin = "1", ClampMax = "3600"))
	float PreparationTimeoutSeconds = 120.0f;

	/// Optional shared base compatibility digest.
	UPROPERTY(EditAnywhere, Category = ModLoader, meta = (DisplayName = "联机基础兼容性 SHA-256"))
	FString NetworkBaseCompatibilitySha256;

	/// Legacy package, release ID and gameplay compatibility digest.
	UPROPERTY(EditAnywhere, Category = ModLoader,
	          meta = (DisplayName = "玩法发行映射", ToolTip = "每项格式为归档 SHA-256=发行 ID=兼容性 SHA-256。"))
	TArray<FString> GameplayReleases;

	/// Ordered provider instances. Each name has a settings section.
	UPROPERTY(EditAnywhere, Category = ModDistribution,
	          meta = (DisplayName = "启用的分发平台",
	                  ToolTip = "添加实例名称后，在下方的平台实例设置中填写参数。移除实例时保留原有配置。"))
	TArray<FString> EnabledProviders;

	/// Empty selects the first enabled instance.
	UPROPERTY(EditAnywhere, Category = ModDistribution, meta = (DisplayName = "默认分发平台"))
	FString DefaultProvider;

	/// Enable remote provider operations.
	UPROPERTY(EditAnywhere, Category = ModDistribution, meta = (DisplayName = "启用平台下载"))
	bool bEnablePlatformDownloads = false;

	/// Discover manually installed packages.
	UPROPERTY(EditAnywhere, Category = ModDistribution, meta = (DisplayName = "允许手动放置本地 Mod"))
	bool bEnableLocalModPlacement = true;

	/// Automatic follows the local placement policy.
	UPROPERTY(EditAnywhere, Category = ModDistribution,
	          meta = (DisplayName = "允许导入 Mod", ToolTip = "自动模式下跟随“允许手动放置本地 Mod”。"))
	EModSettingOverride EnableModImport = EModSettingOverride::Automatic;

	/// Allow searching across configured providers.
	UPROPERTY(EditAnywhere, Category = ModDistribution, meta = (DisplayName = "允许跨平台搜索"))
	bool bEnableCrossProviderSearch = true;

	/// Enable provider subscription operations.
	UPROPERTY(EditAnywhere, Category = ModDistribution, meta = (DisplayName = "允许订阅"))
	bool bEnableSubscriptions = true;

	/// Reconcile remote subscriptions automatically.
	UPROPERTY(EditAnywhere, Category = ModDistribution, meta = (DisplayName = "同步订阅"))
	bool bEnableSubscriptionSync = true;

	/// Extra mobile cook flavors included in the author SDK.
	UPROPERTY(EditAnywhere, Category = ModDistribution,
	          meta = (DisplayName = "Mod Cook 目标",
	                  ToolTip = "为纯内容 Mod 添加移动端 Cook 目标。修改后需重新构建宿主并生成 SDK。"))
	TArray<FString> ModCookTargets;

	/// Settings for each enabled instance in configuration order.
	UPROPERTY(EditAnywhere, EditFixedSize, Category = ModDistribution,
	          meta = (DisplayName = "平台实例设置", TitleProperty = "InstanceName", EditFixedOrder, NoResetToDefault))
	TArray<FModProjectProvider> Providers;

	/// Install packages after successful downloads.
	UPROPERTY(EditAnywhere, Category = ModManagement, meta = (DisplayName = "下载后自动安装"))
	bool bAutoInstallAfterDownload = true;

	/// Fetch missing dependencies during installation.
	UPROPERTY(EditAnywhere, Category = ModManagement, meta = (DisplayName = "自动下载依赖"))
	bool bAutoDownloadDependencies = true;

	/// Discover newer Mod releases.
	UPROPERTY(EditAnywhere, Category = ModManagement, meta = (DisplayName = "检查更新"))
	bool bEnableUpdateCheck = true;

	/// Automatically apply available updates.
	UPROPERTY(EditAnywhere, Category = ModManagement, meta = (DisplayName = "自动更新"))
	bool bEnableAutoUpdate = false;

	/// Allow management of installed versions.
	UPROPERTY(EditAnywhere, Category = ModManagement, meta = (DisplayName = "启用版本管理"))
	bool bEnableVersionManagement = true;

	/// Allow switching named Mod profiles.
	UPROPERTY(EditAnywhere, Category = ModManagement, meta = (DisplayName = "启用 Mod 配置方案"))
	bool bEnableProfiles = true;

	/// Enable Mod pack operations.
	UPROPERTY(EditAnywhere, Category = ModManagement, meta = (DisplayName = "启用 Mod 整合包"))
	bool bEnableModPacks = true;

	/// Reconcile multiplayer Mod requirements.
	UPROPERTY(EditAnywhere, Category = ModManagement, meta = (DisplayName = "启用联机同步"))
	bool bEnableMultiplayerSync = true;

	/// Local manifest path, absolute or relative to the project.
	UPROPERTY(EditAnywhere, Category = ModManagement, meta = (DisplayName = "服务器清单路径"))
	FString ServerManifest;

	/// Additional server requirements in Guid,Version,Requirement form.
	UPROPERTY(EditAnywhere, Category = ModManagement, meta = (DisplayName = "服务器 Mod 列表"))
	TArray<FString> ServerMods;

	/// Provider names permitted for multiplayer synchronization.
	UPROPERTY(EditAnywhere, Category = ModManagement, meta = (DisplayName = "联机允许的分发平台"))
	TArray<FString> MultiplayerAllowedProviders;

	/// Available scope identifiers for API exports.
	UPROPERTY(EditAnywhere, Category = ModExportMetadata, meta = (DisplayName = "API 作用域"))
	TArray<FString> APIScopes;

	/// Available thread policies for API exports.
	UPROPERTY(EditAnywhere, Category = ModExportMetadata, meta = (DisplayName = "API 调用线程"))
	TArray<FString> APIThreads;

	/// Game-defined permission identifiers for API exports.
	UPROPERTY(EditAnywhere, Category = ModExportMetadata, meta = (DisplayName = "API 权限"))
	TArray<FString> APIPermissions;

	/// Available source scopes for event exports.
	UPROPERTY(EditAnywhere, Category = ModExportMetadata, meta = (DisplayName = "事件源作用域"))
	TArray<FString> EventSourceScopes;

	/// Available event delivery policies.
	UPROPERTY(EditAnywhere, Category = ModExportMetadata, meta = (DisplayName = "事件发布规则"))
	TArray<FString> EventPublishRules;

private:
	/// Serialized values shown to the user before the current edit.
	TMap<FString, FString> SavedValues;
};
