// Copyright (c) 2026 Nelaric Contributors
/** @file ModSettingsPage.h
 * @brief Shared editor support for independent pages in DefaultGameMod.ini.
 */
#pragma once

#include "CoreMinimal.h"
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
 * @details Editable scalar fields and string arrays use their category as
 * the INI section unless ModConfigSection supplies a stable key.
 * Nested records supply their own section names.
 */
UCLASS(Abstract, Transient)
class MODFRAMEWORKEDITOR_API UModSettingsPage : public UObject
{
	GENERATED_BODY()

public:
	/** @brief Reads page values and remembers their serialized state.
	 * @pre Called on the game thread after configuration initialization.
	 * @failure An unreadable file disables saving until the next successful load.
	 */
	void LoadSettings();

	/** @brief Writes only edited keys and refreshes the GameMod hierarchy.
	 * @return True if the save succeeded or no keys changed.
	 * @failure Rejects invalid edits and reports file errors in the editor.
	 */
	bool SaveSettings();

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
