// Copyright (c) 2026 Nelaric Contributors
/** @file ModSettingsPage.h
 * @brief Shared editor support for independent pages in DefaultGameMod.ini.
 */
#pragma once

#include "CoreMinimal.h"
#include "UObject/StrongObjectPtr.h"
#include "ModSettingsPage.generated.h"

/// An omitted key inherits its value from another Mod policy.
UENUM()
enum class EModSettingOverride : uint8
{
	/// Use the runtime default for this setting.
	Automatic UMETA(DisplayName = "自动"),
	/// Write an explicit true value.
	Enabled UMETA(DisplayName = "启用"),
	/// Write an explicit false value.
	Disabled UMETA(DisplayName = "禁用")
};

/** @brief Edits the named sections of a single GameMod settings page.
 * @details ModConfigSection on the page class names the default INI section.
 * Properties can override it. Nested records supply their own sections.
 * Category only controls the grouping shown in the editor.
 */
UCLASS(Abstract, Transient, MinimalAPI)
class UModSettingsPage : public UObject
{
	GENERATED_BODY()

public:
	/** @brief Reads page values and remembers their serialized state.
	 * @pre Called on the game thread after configuration initialization.
	 * @failure An unreadable file disables saving until the next successful load.
	 */
	MODFRAMEWORKEDITOR_API void LoadSettings();

	/** @brief Writes only edited keys and refreshes the GameMod hierarchy.
	 * @return True if the save succeeded or no keys changed.
	 * @failure Rejects invalid edits and reports file errors in the editor.
	 */
	MODFRAMEWORKEDITOR_API bool SaveSettings();

protected:
	/** @brief Checks this page before committing its edits.
	 * @return An empty message on success or a reason to reject the edit.
	 */
	virtual FText ValidateSettings() const
	{
		return FText::GetEmpty();
	}

	/** @brief Resolves inherited values and prepares the nested records.
	 */
	virtual void OnSettingsLoaded()
	{
	}

	/** @brief Enumerates additional INI sections represented by editable records.
	 * @param Visit Receives the section, type and borrowed record address.
	 */
	virtual void VisitSections(TFunctionRef<void(const FString&, const UStruct&, void*)> Visit)
	{
	}

private:
	/// Values shown before the current edit, indexed by section and key.
	TMap<FString, FString> SavedValues;
};

/// Editor modules add their pages to the Mod Framework category.
namespace Mod::Editor
{
/** @brief Owns one module's project settings until shutdown.
 * @details Call on the game thread. Each page class identifies a section.
 */
class MODFRAMEWORKEDITOR_API FProjectSettingsPages
{
public:
	/** @brief Registers a page and binds its load and save actions.
	 * @param Page Newly created page, unique among all contributing modules.
	 * @param Title Navigation label. Only the experimental page omits a number.
	 * @param Description Summary shown above the editable properties.
	 * @pre Settings is available and Page specifies ModConfigSection.
	 */
	void Add(UModSettingsPage& Page, const FText& Title, const FText& Description);

	/** @brief Adds an extension's properties to the experimental page.
	 * @param Group Dedicated settings object retained until Reset.
	 * @pre The object is new and its editable properties have display categories.
	 */
	void AddExperimental(UModSettingsPage& Group);

	/** @brief Unregisters this module's pages and releases their objects.
	 * @pre Call at shutdown before unloading the module's reflected types.
	 */
	void Reset();

private:
	/// Native sections hold weak references to these objects.
	TArray<TStrongObjectPtr<UModSettingsPage>> Pages;

	/// Contributions displayed inline in the shared experimental section.
	TArray<TStrongObjectPtr<UModSettingsPage>> ExperimentalGroups;
};
} // namespace Mod::Editor
