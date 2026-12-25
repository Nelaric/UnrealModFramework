// Copyright (c) 2026 Nelaric Contributors
/** @file ModDistributionProjectSettings.cpp
 * @brief Maps provider instances to their own GameMod sections.
 */
#include "ModDistributionProjectSettings.h"

#define LOCTEXT_NAMESPACE "ModDistributionProjectSettings"

FText UModDistributionProjectSettings::ValidateSettings() const
{
	TSet<FName> Names;
	for (const FString& Name : EnabledProviders)
	{
		// A new array row starts empty until the user types its name.
		if (Name.IsEmpty())
		{
			continue;
		}
		if (Name.Len() >= NAME_SIZE || Name != Name.TrimStartAndEnd() || Name.Contains(TEXT("[")) ||
		    Name.Contains(TEXT("]")) || Name.Contains(TEXT("\n")) || Name.Contains(TEXT("\r")))
		{
			return LOCTEXT(
			    "InvalidProvider",
			    "The provider name is too long or contains leading or trailing spaces, brackets or line breaks.");
		}
		const FName Id(*Name);
		if (Id.IsNone() || Names.Contains(Id))
		{
			return LOCTEXT("DuplicateProvider", "Provider names must be unique and cannot be None.");
		}
		Names.Add(Id);
	}
	return FText::GetEmpty();
}

void UModDistributionProjectSettings::OnSettingsLoaded()
{
	Providers.Reset();
	TSet<FName> Seen;
	for (const FString& Name : EnabledProviders)
	{
		const FString Instance = Name.TrimStartAndEnd();
		if (Instance.Len() >= NAME_SIZE)
		{
			continue;
		}
		const FName Id(*Instance);
		if (!Id.IsNone() && !Seen.Contains(Id))
		{
			Seen.Add(Id);
			Providers.AddDefaulted_GetRef().InstanceName = Instance;
		}
	}
}

void UModDistributionProjectSettings::VisitSections(TFunctionRef<void(const FString&, const UStruct&, void*)> Visit)
{
	for (FModProjectProvider& Provider : Providers)
	{
		Visit(TEXT("ModDistribution.Provider.") + Provider.InstanceName, *FModProjectProvider::StaticStruct(),
		      &Provider);
	}
}

#undef LOCTEXT_NAMESPACE
