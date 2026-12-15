// Copyright (c) 2026 Nelaric Contributors
/** @file ModToolbarMenu.h
 * @brief ModFrameworkEditor toolbar shared with the SDK editor.
 */
#pragma once

#include "Brushes/SlateDynamicImageBrush.h"
#include "Styling/AppStyle.h"
#include "Styling/ToolBarStyle.h"
#include "ToolMenus.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SComboButton.h"

namespace Mod::Editor
{
/** @brief Adds a logo menu beside the level editor play controls.
 * @param EntryName Unique name for the button and menu section.
 * @param PluginDirectory Plugin root containing Resources/Icon128.png.
 * @param Label Display name of the toolbar entry.
 * @param ToolTip Hover text for the logo.
 * @pre The caller has resolved the plugin and scoped the menu owner.
 * @return The section where the caller registers its actions.
 */
inline FToolMenuSection& RegisterModToolbarMenu(FName EntryName, const FString& PluginDirectory, const FText& Label,
                                                const FText& ToolTip)
{
	UToolMenus* Menus = UToolMenus::Get();
	UToolMenu* Toolbar = Menus->ExtendMenu(TEXT("LevelEditor.LevelEditorToolBar.User"));
	const FName MenuName = UToolMenus::JoinMenuPaths(Toolbar->GetMenuName(), EntryName);
	const FName IconPath(*(PluginDirectory / TEXT("Resources/Icon128.png")));
	const auto Logo = MakeShared<FSlateDynamicImageBrush>(IconPath, FVector2D(20.0, 20.0));

	FToolMenuEntry Entry(Menus->CurrentOwner(), EntryName, EMultiBlockType::Widget);
	Entry.Label = Label;
	Entry.ToolTip = ToolTip;
	Entry.WidgetData.bSearchable = true;
	Entry.MakeCustomWidget.BindLambda(
	    [MenuName, Logo, ToolTip](const FToolMenuContext&, const FToolMenuCustomWidgetContext&) -> TSharedRef<SWidget>
	    {
		    const auto& Style = FAppStyle::Get().GetWidgetStyle<FToolBarStyle>(TEXT("AssetEditorToolbar"));
		    return SNew(SComboButton)
		        .ComboButtonStyle(&Style.ComboButtonStyle)
		        .ButtonStyle(&Style.ButtonStyle)
		        .ContentPadding(0.0f)
		        .HasDownArrow(false)
		        .ToolTipText(ToolTip)
		        .OnGetMenuContent_Lambda([MenuName]
		                                 { return UToolMenus::Get()->GenerateWidget(MenuName, FToolMenuContext()); })
		        .ButtonContent()[SNew(SImage).Image_Lambda([Logo] { return &Logo.Get(); })];
	    });
	FToolMenuSection& Section =
	    Toolbar->FindOrAddSection(EntryName, FText::GetEmpty(), FToolMenuInsert(NAME_None, EToolMenuInsertType::First));
	Section.AddEntry(Entry);
	return Menus->RegisterMenu(MenuName)->AddSection(EntryName);
}
} // namespace Mod::Editor
