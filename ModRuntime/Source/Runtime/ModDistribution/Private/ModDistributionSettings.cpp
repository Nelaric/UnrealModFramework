// Copyright (c) 2026 Nelaric Contributors
/** @file ModDistributionSettings.cpp
 * @brief Resolves the enabled instance list and login policy without
 * loading platform SDKs.
 */
#include "ModDistributionSettings.h"

#include "Misc/ConfigCacheIni.h"
#include "ModGameConfig.h"
#include "ModProvider.h"

namespace Mod::Distribution
{
namespace
{
constexpr TCHAR DistributionSection[] = TEXT("ModDistribution");
constexpr TCHAR ManagementSection[] = TEXT("ModManagement");

FString ReadString(const TCHAR* Section, const TCHAR* Key)
{
	FString Value;
	GConfig->GetString(Section, Key, Value, Mod::GameModIni());
	return Value.TrimStartAndEnd();
}

void ReadSwitch(const TCHAR* Section, const TCHAR* Key, bool& Setting)
{
	bool Value;
	if (GConfig->GetBool(Section, Key, Value, Mod::GameModIni()))
	{
		Setting = Value;
	}
}
} // namespace

FString FProviderContext::GetSetting(const TCHAR* Key) const
{
	FString Value;
	GConfig->GetString(*Section, Key, Value, Mod::GameModIni());
	return Value;
}

FModDistributionSettings GetSettings()
{
	FModDistributionSettings Settings;
	if (!GConfig)
	{
		return Settings;
	}

	TArray<FString> Instances;
	GConfig->GetArray(DistributionSection, TEXT("EnabledProviders"), Instances, Mod::GameModIni());
	for (const FString& Instance : Instances)
	{
		const FName Name(*Instance.TrimStartAndEnd());
		if (!Name.IsNone())
		{
			Settings.EnabledProviders.AddUnique(Name);
		}
	}
	Settings.DefaultProvider = FName(*ReadString(DistributionSection, TEXT("DefaultProvider")));
	if (Settings.DefaultProvider.IsNone() && !Settings.EnabledProviders.IsEmpty())
	{
		Settings.DefaultProvider = Settings.EnabledProviders[0];
	}

	ReadSwitch(DistributionSection, TEXT("bEnablePlatformDownloads"), Settings.bEnablePlatformDownloads);
	ReadSwitch(DistributionSection, TEXT("bEnableLocalModPlacement"), Settings.bEnableLocalModPlacement);
	Settings.bEnableModImport = Settings.bEnableLocalModPlacement;
	ReadSwitch(DistributionSection, TEXT("bEnableModImport"), Settings.bEnableModImport);
	ReadSwitch(DistributionSection, TEXT("bEnableCrossProviderSearch"), Settings.bEnableCrossProviderSearch);
	ReadSwitch(DistributionSection, TEXT("bEnableSubscriptions"), Settings.bEnableSubscriptions);
	ReadSwitch(DistributionSection, TEXT("bEnableSubscriptionSync"), Settings.bEnableSubscriptionSync);

	ReadSwitch(ManagementSection, TEXT("bAutoInstallAfterDownload"), Settings.bAutoInstallAfterDownload);
	ReadSwitch(ManagementSection, TEXT("bAutoDownloadDependencies"), Settings.bAutoDownloadDependencies);
	ReadSwitch(ManagementSection, TEXT("bEnableUpdateCheck"), Settings.bEnableUpdateCheck);
	ReadSwitch(ManagementSection, TEXT("bEnableVersionManagement"), Settings.bEnableVersionManagement);
	ReadSwitch(ManagementSection, TEXT("bEnableProfiles"), Settings.bEnableProfiles);
	ReadSwitch(ManagementSection, TEXT("bEnableModPacks"), Settings.bEnableModPacks);
	ReadSwitch(ManagementSection, TEXT("bEnableMultiplayerSync"), Settings.bEnableMultiplayerSync);
	ReadSwitch(ManagementSection, TEXT("bEnableAutoUpdate"), Settings.bEnableAutoUpdate);
	return Settings;
}

TArray<FName> GetEnabledProviders()
{
	FModDistributionSettings Settings = GetSettings();
	return Settings.bEnablePlatformDownloads ? MoveTemp(Settings.EnabledProviders) : TArray<FName>();
}

bool GetProviderSettings(FName Provider, FModProviderSettings& OutSettings)
{
	OutSettings = {};
	const FModDistributionSettings Settings = GetSettings();
	if (!Settings.bEnablePlatformDownloads)
	{
		return false;
	}

	const FName* Instance =
	    Settings.EnabledProviders.FindByKey(Provider.IsNone() ? Settings.DefaultProvider : Provider);
	if (!Instance)
	{
		return false;
	}

	FModProviderSettings Route;
	Route.Provider = *Instance;
	Route.Section = TEXT("ModDistribution.Provider.") + Instance->ToString();
	const TCHAR* Section = *Route.Section;
	const FString Type = ReadString(Section, TEXT("Type"));
	Route.Type = Type.IsEmpty() ? *Instance : FName(*Type);
	if (Route.Type.IsNone())
	{
		return false;
	}

	const FString Mode = ReadString(Section, TEXT("LoginMode"));
	if (Mode.Equals(TEXT("Explicit"), ESearchCase::IgnoreCase))
	{
		Route.LoginMode = EModProviderLoginMode::Explicit;
	}
	else if (Mode.Equals(TEXT("Anonymous"), ESearchCase::IgnoreCase))
	{
		Route.LoginMode = EModProviderLoginMode::Anonymous;
	}
	else if (!Mode.IsEmpty() && !Mode.Equals(TEXT("Auto"), ESearchCase::IgnoreCase))
	{
		// A misspelling must never grant permission to try platform credentials.
		return false;
	}

	Route.BaseUrl = ReadString(Section, TEXT("BaseUrl"));
	Route.GameId = ReadString(Section, TEXT("GameId"));
	OutSettings = MoveTemp(Route);
	return true;
}
} // namespace Mod::Distribution
