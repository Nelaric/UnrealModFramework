// Copyright (c) 2026 Nelaric Contributors
/** @file ModDistributionEditorModule.cpp
 * @brief Contributes distribution pages and provider details while the extension is loaded.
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
		auto& Basic = Children.AddGroup(TEXT("Identity"), LOCTEXT("Identity", "基本信息"), true);
		Basic.AddPropertyRow(Instance);
		Basic.AddPropertyRow(Type);
		Basic.AddPropertyRow(Field(GET_MEMBER_NAME_CHECKED(FModProjectProvider, GameId)));

		auto& Connection = Children.AddGroup(TEXT("Connection"), LOCTEXT("Connection", "连接与认证"), true);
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
		{ return Children.AddGroup(TEXT("Adapter"), LOCTEXT("Adapter", "平台专属设置"), true); };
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

		ProjectPages.Add(*NewObject<UModDistributionProjectSettings>(), LOCTEXT("Platforms", "4. 分发平台"),
		                 LOCTEXT("PlatformsDescription", "配置平台实例、跨平台搜索和订阅。"));
		ProjectPages.Add(*NewObject<UModInstallationProjectSettings>(), LOCTEXT("Installation", "5. 获取与安装"),
		                 LOCTEXT("InstallationDescription", "选择 Mod 获取渠道和下载后的安装方式。"));
		ProjectPages.Add(*NewObject<UModUpdatesProjectSettings>(), LOCTEXT("Updates", "6. 更新与版本"),
		                 LOCTEXT("UpdatesDescription", "配置更新检查、自动更新和已安装版本的管理。"));
		ProjectPages.Add(*NewObject<UModProfilesProjectSettings>(), LOCTEXT("Profiles", "7. 配置方案与整合包"),
		                 LOCTEXT("ProfilesDescription", "选择玩家可使用的 Mod 配置方案和整合包功能。"));
		ProjectPages.Add(*NewObject<UModMultiplayerProjectSettings>(), LOCTEXT("Multiplayer", "8. 联机同步"),
		                 LOCTEXT("MultiplayerDescription", "配置联机同步、服务器要求和允许的分发平台。"));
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
