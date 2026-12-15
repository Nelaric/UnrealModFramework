// Copyright (c) 2026 Nelaric Contributors
/** @file ModDistributionEditorModule.cpp
 * @brief Registers distribution settings only while the extension is loaded.
 */
#include "ModDistributionProjectSettings.h"

#include "ISettingsModule.h"
#include "ISettingsSection.h"
#include "Modules/ModuleManager.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

#define LOCTEXT_NAMESPACE "ModDistributionEditor"

namespace Mod::Distribution
{
class FModDistributionEditorModule final : public IModuleInterface
{
public:
	void StartupModule() override
	{
		if (IsRunningCommandlet())
		{
			return;
		}
		Page.Reset(NewObject<UModDistributionProjectSettings>());
		Page->LoadSettings();
		auto& Settings = FModuleManager::LoadModuleChecked<ISettingsModule>(TEXT("Settings"));
		if (const auto Section = Settings.RegisterSettings(
		        TEXT("Project"), TEXT("Plugins"), TEXT("ModDistribution"), LOCTEXT("Title", "Mod Distribution"),
		        LOCTEXT("Description", "配置 Mod 平台、登录、安装和更新。修改保存到 Config/DefaultGameMod.ini。"),
		        Page.Get()))
		{
			Section->OnSelect().BindUObject(Page.Get(), &UModSettingsPage::LoadSettings);
			Section->OnSave().BindUObject(Page.Get(), &UModSettingsPage::SaveSettings);
		}
	}

	void ShutdownModule() override
	{
		if (auto* Settings = FModuleManager::GetModulePtr<ISettingsModule>(TEXT("Settings")))
		{
			Settings->UnregisterSettings(TEXT("Project"), TEXT("Plugins"), TEXT("ModDistribution"));
		}
		Page.Reset();
	}

private:
	TStrongObjectPtr<UModSettingsPage> Page;
};
} // namespace Mod::Distribution

IMPLEMENT_MODULE(Mod::Distribution::FModDistributionEditorModule, ModDistributionEditor);

#undef LOCTEXT_NAMESPACE
