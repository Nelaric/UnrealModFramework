// Copyright (c) 2026 Nelaric Contributors
/** @file ModProjectSettings.cpp
 * @brief Edits Mod defaults while preserving unrelated project settings.
 */
#include "ModProjectSettings.h"

#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "IDetailCustomization.h"
#include "IDetailPropertyRow.h"
#include "ISettingsModule.h"
#include "ISettingsSection.h"
#include "ModExportMetadataOptions.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "PropertyHandle.h"
#include "UObject/UnrealType.h"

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

FText UModSDKProjectSettings::ValidateSettings() const
{
	if (!IsSDKName(PluginName) || !IsSDKName(NativeNamespace) ||
	    PluginName.Equals(TEXT("ModDevelopmentSDKEditor"), ESearchCase::IgnoreCase))
	{
		return LOCTEXT("InvalidName", "SDK plugin names and namespaces must start with a letter and contain at most 80 "
		                              "ASCII letters, digits or underscores. ModDevelopmentSDKEditor is reserved.");
	}
	if (!IsSDKVersion(SDKVersion))
	{
		return LOCTEXT("InvalidVersion", "Enter three version numbers separated by dots, such as 1.0.0, or leave the "
		                                 "version empty to use the default.");
	}
	return FText::GetEmpty();
}

void UModExportProjectSettings::OnSettingsLoaded()
{
	using namespace Mod::ExportMetadata;
	// The export reader distinguishes absent options from deliberately cleared lists.
	APIScopes = FOptions::Load(EOptionKind::APIScope);
	APIThreads = FOptions::Load(EOptionKind::APIThread);
	APIPermissions = FOptions::Load(EOptionKind::APIPermission);
	EventSourceScopes = FOptions::Load(EOptionKind::EventSourceScope);
	EventPublishRules = FOptions::Load(EOptionKind::EventPublishRule);
}

namespace Mod::Editor
{
namespace
{
// Extensions own their objects. The layout only borrows them while they are registered.
TArray<TWeakObjectPtr<UModSettingsPage>> RegisteredExperiments;

/// Displays optional groups beside the framework's experimental settings.
class FExperimentalDetails final : public IDetailCustomization
{
public:
	void CustomizeDetails(IDetailLayoutBuilder& Builder) override
	{
		for (const auto& Experiment : RegisteredExperiments)
		{
			if (UModSettingsPage* Group = Experiment.Get())
			{
				AddGroup(Builder, Group);
			}
		}
	}

private:
	static void AddGroup(IDetailLayoutBuilder& Builder, UModSettingsPage* Group)
	{
		// External objects have no section of their own to receive the settings editor's save event.
		const auto Save = FSimpleDelegate::CreateWeakLambda(Group, [Group] { Group->SaveSettings(); });
		for (TFieldIterator<FProperty> Field(Group->GetClass()); Field; ++Field)
		{
			if (!Field->HasAnyPropertyFlags(CPF_Edit))
			{
				continue;
			}
			auto& Category = Builder.EditCategory(FName(*Field->GetMetaData(TEXT("Category"))));
			if (auto* Row = Category.AddExternalObjectProperty({Group}, Field->GetFName()))
			{
				if (const auto Handle = Row->GetPropertyHandle())
				{
					Handle->SetOnPropertyValueChanged(Save);
					Handle->SetOnChildPropertyValueChanged(Save);
				}
			}
		}
	}
};
} // namespace

void FProjectSettingsPages::Add(UModSettingsPage& Page, const FText& Title, const FText& Description)
{
	Pages.Emplace(&Page);
	Page.LoadSettings();
	auto& Settings = FModuleManager::LoadModuleChecked<ISettingsModule>(TEXT("Settings"));
	if (const auto Section = Settings.RegisterSettings(TEXT("Project"), TEXT("ModFramework"),
	                                                   Page.GetClass()->GetFName(), Title, Description, &Page))
	{
		Section->OnSelect().BindUObject(&Page, &UModSettingsPage::LoadSettings);
		Section->OnSave().BindUObject(&Page, &UModSettingsPage::SaveSettings);
	}
}

void FProjectSettingsPages::AddExperimental(UModSettingsPage& Group)
{
	ExperimentalGroups.Emplace(&Group);
	Group.LoadSettings();
	auto& Editor = FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));
	if (RegisteredExperiments.IsEmpty())
	{
		Editor.RegisterCustomClassLayout(
		    UModExperimentalProjectSettings::StaticClass()->GetFName(),
		    FOnGetDetailCustomizationInstance::CreateLambda([] { return MakeShared<FExperimentalDetails>(); }));
	}
	RegisteredExperiments.Add(&Group);
	Editor.NotifyCustomizationModuleChanged();
}

void FProjectSettingsPages::Reset()
{
	if (auto* Settings = FModuleManager::GetModulePtr<ISettingsModule>(TEXT("Settings")))
	{
		for (const auto& Page : Pages)
		{
			Settings->UnregisterSettings(TEXT("Project"), TEXT("ModFramework"), Page->GetClass()->GetFName());
		}
	}
	Pages.Reset();

	if (ExperimentalGroups.IsEmpty())
	{
		return;
	}
	for (const auto& Group : ExperimentalGroups)
	{
		RegisteredExperiments.Remove(Group.Get());
	}
	if (auto* Editor = FModuleManager::GetModulePtr<FPropertyEditorModule>(TEXT("PropertyEditor")))
	{
		if (RegisteredExperiments.IsEmpty())
		{
			Editor->UnregisterCustomClassLayout(UModExperimentalProjectSettings::StaticClass()->GetFName());
		}
		Editor->NotifyCustomizationModuleChanged();
	}
	ExperimentalGroups.Reset();
}
} // namespace Mod::Editor

void UModExperimentalProjectSettings::OnSettingsLoaded()
{
	for (const auto& Experiment : Mod::Editor::RegisteredExperiments)
	{
		if (UModSettingsPage* Group = Experiment.Get())
		{
			Group->LoadSettings();
		}
	}
}

#undef LOCTEXT_NAMESPACE
