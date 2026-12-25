// Copyright (c) 2026 Nelaric Contributors
/** @file ModDistributionEditorModule.cpp
 * @brief Adds provider details and settings for the distribution extension.
 */
#include "ModDistributionProjectSettings.h"

#include "DetailWidgetRow.h"
#include "IDetailChildrenBuilder.h"
#include "IDetailGroup.h"
#include "IPropertyTypeCustomization.h"
#include "IPropertyUtilities.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "PropertyHandle.h"
#include "UObject/UObjectGlobals.h"

#define LOCTEXT_NAMESPACE "ModDistributionEditor"

namespace Mod::Distribution
{
namespace
{
/// Each provider keeps its full record when the visible adapter fields change.
class FProviderDetails final : public IPropertyTypeCustomization
{
public:
	void CustomizeHeader(TSharedRef<IPropertyHandle> Provider, FDetailWidgetRow& Row,
	                     IPropertyTypeCustomizationUtils&) override
	{
		FText Name;
		Provider->GetChildHandle(GET_MEMBER_NAME_CHECKED(FModProjectProvider, InstanceName))
		    ->GetValueAsDisplayText(Name);
		Row.NameContent()[Provider->CreatePropertyNameWidget(Name)];
	}

	void CustomizeChildren(TSharedRef<IPropertyHandle> Provider, IDetailChildrenBuilder& Children,
	                       IPropertyTypeCustomizationUtils& Utils) override
	{
		const auto Field = [&Provider](FName Name) { return Provider->GetChildHandle(Name).ToSharedRef(); };
		const auto Instance = Field(GET_MEMBER_NAME_CHECKED(FModProjectProvider, InstanceName));
		const auto Type = Field(GET_MEMBER_NAME_CHECKED(FModProjectProvider, Type));
		auto& Basic = Children.AddGroup(TEXT("Identity"), LOCTEXT("Identity", "Basic Information"), true);
		Basic.AddPropertyRow(Instance);
		Basic.AddPropertyRow(Type);
		Basic.AddPropertyRow(Field(GET_MEMBER_NAME_CHECKED(FModProjectProvider, GameId)));

		auto& Connection =
		    Children.AddGroup(TEXT("Connection"), LOCTEXT("Connection", "Connection and Authentication"), true);
		Connection.AddPropertyRow(Field(GET_MEMBER_NAME_CHECKED(FModProjectProvider, LoginMode)));
		Connection.AddPropertyRow(Field(GET_MEMBER_NAME_CHECKED(FModProjectProvider, BaseUrl)));
		Connection.AddPropertyRow(Field(GET_MEMBER_NAME_CHECKED(FModProjectProvider, UploadUrl)));

		if (const auto Utilities = Utils.GetPropertyUtilities())
		{
			Type->SetOnPropertyValueChanged(
			    FSimpleDelegate::CreateSP(Utilities.ToSharedRef(), &IPropertyUtilities::RequestForceRefresh));
		}
		// Match the runtime adapter lookup, including an omitted Type.
		FString Adapter;
		Type->GetValue(Adapter);
		Adapter.TrimStartAndEndInline();
		if (Adapter.IsEmpty())
		{
			Instance->GetValue(Adapter);
		}

		const auto Specific = [&Children]() -> IDetailGroup&
		{ return Children.AddGroup(TEXT("Adapter"), LOCTEXT("Adapter", "Platform Settings"), true); };
		if (Adapter.Equals(TEXT("Nexus"), ESearchCase::IgnoreCase))
		{
			Specific().AddPropertyRow(Field(GET_MEMBER_NAME_CHECKED(FModProjectProvider, GameDomain)));
		}
		else if (Adapter.Equals(TEXT("Modio"), ESearchCase::IgnoreCase))
		{
			auto& Modio = Specific();
			Modio.AddPropertyRow(Field(GET_MEMBER_NAME_CHECKED(FModProjectProvider, ApiKey)));
			Modio.AddPropertyRow(Field(GET_MEMBER_NAME_CHECKED(FModProjectProvider, Portal)));
			Modio.AddPropertyRow(Field(GET_MEMBER_NAME_CHECKED(FModProjectProvider, LogoPath)));
		}
		else if (Adapter.Equals(TEXT("Blueprint"), ESearchCase::IgnoreCase))
		{
			Specific().AddPropertyRow(Field(GET_MEMBER_NAME_CHECKED(FModProjectProvider, ProviderClass)));
		}
	}
};
} // namespace

class FModDistributionEditorModule final : public IModuleInterface
{
public:
	void StartupModule() override
	{
		if (IsRunningCommandlet())
		{
			return;
		}
		auto& Editor = FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));
		Editor.RegisterCustomPropertyTypeLayout(
		    FModProjectProvider::StaticStruct()->GetFName(),
		    FOnGetPropertyTypeCustomizationInstance::CreateLambda([] { return MakeShared<FProviderDetails>(); }));

		ProjectPages.Add(*NewObject<UModDistributionProjectSettings>(),
		                 LOCTEXT("Platforms", "4. Distribution Platforms"),
		                 LOCTEXT("PlatformsDescription",
		                         "Configure provider instances, cross-platform searches and subscriptions."));
		ProjectPages.Add(
		    *NewObject<UModInstallationProjectSettings>(), LOCTEXT("Installation", "5. Acquisition and Installation"),
		    LOCTEXT("InstallationDescription", "Choose where to get Mods and how to install them after download."));
		ProjectPages.Add(
		    *NewObject<UModUpdatesProjectSettings>(), LOCTEXT("Updates", "6. Updates and Versions"),
		    LOCTEXT("UpdatesDescription", "Configure update checks, automatic updates and installed versions."));
		ProjectPages.Add(
		    *NewObject<UModProfilesProjectSettings>(), LOCTEXT("Profiles", "7. Profiles and Mod Packs"),
		    LOCTEXT("ProfilesDescription", "Choose which profile and Mod pack features are available to players."));
		ProjectPages.Add(*NewObject<UModMultiplayerProjectSettings>(),
		                 LOCTEXT("Multiplayer", "8. Multiplayer Synchronization"),
		                 LOCTEXT("MultiplayerDescription",
		                         "Configure multiplayer synchronization, server requirements and allowed providers."));
	}

	void ShutdownModule() override
	{
		if (IsRunningCommandlet())
		{
			return;
		}
		ProjectPages.Reset();
		if (auto* Editor = FModuleManager::GetModulePtr<FPropertyEditorModule>(TEXT("PropertyEditor")))
		{
			Editor->UnregisterCustomPropertyTypeLayout(FModProjectProvider::StaticStruct()->GetFName());
			Editor->NotifyCustomizationModuleChanged();
		}
	}

private:
	Mod::Editor::FProjectSettingsPages ProjectPages;
};
} // namespace Mod::Distribution

IMPLEMENT_MODULE(Mod::Distribution::FModDistributionEditorModule, ModDistributionEditor);

#undef LOCTEXT_NAMESPACE
