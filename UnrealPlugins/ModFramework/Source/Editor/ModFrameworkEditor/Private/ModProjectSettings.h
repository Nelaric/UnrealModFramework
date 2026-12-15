// Copyright (c) 2026 Nelaric Contributors
/** @file ModProjectSettings.h
 * @brief Game project settings displayed in the Mod editor panel.
 */
#pragma once

#include "CoreMinimal.h"
#include "ModSettingsPage.h"
#include "ModProjectSettings.generated.h"

/// Framework settings for host builds, loader policy and API exports.
UCLASS(Transient)
class UModProjectSettings final : public UModSettingsPage
{
	GENERATED_BODY()

public:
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

	/// Extra mobile cook flavors included in the author SDK.
	UPROPERTY(EditAnywhere, Category = ModSDK,
	          meta = (DisplayName = "Mod Cook 目标",
	                  ToolTip = "为纯内容 Mod 添加移动端 Cook 目标。修改后需重新构建宿主并生成 SDK。"))
	TArray<FString> ModCookTargets;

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
	/** @brief Checks the SDK identifiers and version before writing them.
	 * @return A validation message, empty for valid SDK settings.
	 */
	FText ValidateSettings() const override;

	/// Resolves built-in export lists when no explicit value was supplied.
	void OnSettingsLoaded() override;
};
