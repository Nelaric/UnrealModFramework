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

	/// Fix the portable content mode when generating the author SDK.
	UPROPERTY(EditAnywhere, Category = "实验性",
	          meta = (ModConfigSection = "ModSDK", DisplayName = "启用跨平台Mod",
	                  ToolTip = "勾选后，SDK 会将源资产打入跨平台包。修改后需重新生成 SDK。"))
	bool bEnableCrossPlatformMod = false;

	/// Discover local packages when the loader starts.
	UPROPERTY(EditAnywhere, Category = ModLoader, meta = (DisplayName = "启动时加载 Mod"))
	bool bLoadAtStartup = true;

	/// Watch the local directory for new packages.
	UPROPERTY(EditAnywhere, Category = ModLoader, meta = (DisplayName = "监听 Mod 目录"))
	bool bWatchForChanges = true;

	/// Start the default extension session at world startup.
	UPROPERTY(EditAnywhere, Category = ModLoader, meta = (DisplayName = "自动准备 World"))
	bool bPrepareWorldAtStartup = true;

	/// Select every eligible package during the built-in startup scan.
	UPROPERTY(EditAnywhere, Category = ModLoader, meta = (DisplayName = "默认启用全部 Mod"))
	bool bEnableAllMods = true;

	/// Archive and cache preparation budget in seconds.
	UPROPERTY(EditAnywhere, Category = ModLoader,
	          meta = (DisplayName = "加载准备超时（秒）", ClampMin = "1", ClampMax = "3600"))
	float PreparationTimeoutSeconds = 120.0f;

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
