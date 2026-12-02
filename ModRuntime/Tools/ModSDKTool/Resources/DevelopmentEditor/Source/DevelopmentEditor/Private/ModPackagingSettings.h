// Copyright (c) 2026 Nelaric Contributors
/** @file ModPackagingSettings.h */
#pragma once

#include "Engine/DeveloperSettings.h"
#include "Engine/EngineTypes.h"

#include "ModPackagingSettings.generated.h"

/// Mod packaging options.
UCLASS(Config = EditorPerProjectUserSettings, MinimalAPI, meta = (DisplayName = "Mod 打包"))
class UModPackagingSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	/// Packages the content of the open project.
	UPROPERTY(Config, EditAnywhere, Category = "Mod", meta = (DisplayName = "打包当前工程内容"))
	bool bPackageProjectContent = false;

	/// Selected content plugin.
	UPROPERTY(Config, EditAnywhere, Category = "Mod",
	          meta = (DisplayName = "Mod 内容插件", GetOptions = "GetModPluginNames",
	                  EditCondition = "!bPackageProjectContent"))
	FString PluginName;

	/// Published mod version.
	UPROPERTY(Config, EditAnywhere, Category = "Mod",
	          meta = (DisplayName = "Mod 版本", ToolTip = "三段数字版本，例如 1.0.0。已存在的包不会被覆盖。"))
	FString ModVersion = TEXT("1.0.0");

	/// Optional JSON describing this package's World extensions.
	UPROPERTY(Config, EditAnywhere, Category = "Mod", meta = (DisplayName = "Mod 扩展清单", FilePathFilter = "json"))
	FFilePath ExtensionsFile;

	/// Published output folder.
	UPROPERTY(Config, EditAnywhere, Category = "Packaging",
	          meta = (DisplayName = "输出目录", ToolTip = "留空使用项目 Saved/PackagedMods 目录。"))
	FDirectoryPath OutputDirectory;

	/// Build timeout in minutes.
	UPROPERTY(Config, EditAnywhere, Category = "Packaging", AdvancedDisplay,
	          meta = (DisplayName = "超时（分钟）", ClampMin = "1", ClampMax = "1440"))
	int32 TimeoutMinutes = 120;

public:
	/// Resolves the output folder to an absolute filesystem path.
	FString ResolveOutputDirectory() const;

	FName GetContainerName() const override;
	FName GetCategoryName() const override;
	FName GetSectionName() const override;
	FText GetSectionText() const override;

private:
	UFUNCTION()
	TArray<FString> GetModPluginNames() const;
};
