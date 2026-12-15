// Copyright (c) 2026 Nelaric Contributors
/** @file ModProjectSettings.cpp
 * @brief Edits Mod defaults while preserving unrelated project settings.
 */
#include "ModProjectSettings.h"

#include "ModExportMetadataOptions.h"

#define LOCTEXT_NAMESPACE "ModProjectSettings"

namespace
{
bool IsSDKName(const FString& Name)
{
	if (Name.IsEmpty())
	{
		return true;
	}
	if (Name.Len() > 80 || !FChar::IsAlpha(Name[0]))
	{
		return false;
	}
	for (const TCHAR C : Name)
	{
		if (C > 127 || (!FChar::IsAlnum(C) && C != '_'))
		{
			return false;
		}
	}
	return true;
}

bool IsSDKVersion(const FString& Version)
{
	if (Version.IsEmpty())
	{
		return true;
	}
	int32 Dots = 0;
	bool bHasDigit = false;
	for (const TCHAR C : Version)
	{
		if (C >= '0' && C <= '9')
		{
			bHasDigit = true;
		}
		else if (C == '.' && bHasDigit)
		{
			++Dots;
			bHasDigit = false;
		}
		else
		{
			return false;
		}
	}
	return bHasDigit && Dots == 2;
}

} // namespace

FText UModProjectSettings::ValidateSettings() const
{
	if (!IsSDKName(PluginName) || !IsSDKName(NativeNamespace) ||
	    PluginName.Equals(TEXT("ModDevelopmentSDKEditor"), ESearchCase::IgnoreCase))
	{
		return LOCTEXT("InvalidName", "SDK 插件名和命名空间须以英文字母开头，仅含字母、数字和下划线，最多 "
		                              "80 个字符。插件名不能使用 ModDevelopmentSDKEditor。");
	}
	if (!IsSDKVersion(SDKVersion))
	{
		return LOCTEXT("InvalidVersion", "SDK 版本请填写三段数字，例如 1.0.0，或留空使用默认值。");
	}
	return FText::GetEmpty();
}

void UModProjectSettings::OnSettingsLoaded()
{
	using namespace Mod::ExportMetadata;
	// The export reader distinguishes absent options from deliberately cleared lists.
	APIScopes = FOptions::Load(EOptionKind::APIScope);
	APIThreads = FOptions::Load(EOptionKind::APIThread);
	APIPermissions = FOptions::Load(EOptionKind::APIPermission);
	EventSourceScopes = FOptions::Load(EOptionKind::EventSourceScope);
	EventPublishRules = FOptions::Load(EOptionKind::EventPublishRule);
}

#undef LOCTEXT_NAMESPACE
