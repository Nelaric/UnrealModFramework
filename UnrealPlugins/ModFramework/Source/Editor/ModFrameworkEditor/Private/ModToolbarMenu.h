// Copyright (c) 2026 Nelaric Contributors
/** @file ModToolbarMenu.h
 * @brief Shares the ModFrameworkEditor toolbar button with the generated DevelopmentEditor
 * module.
 */
#pragma once

#include "Brushes/SlateDynamicImageBrush.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateTypes.h"
#include "ToolMenus.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SComboButton.h"

namespace Mod::Editor
{
/** @brief Registers an icon-only menu button next to the level editor play controls.
 * @param EntryName Unique toolbar
 * entry and menu section name.
 * @param PluginDirectory Root of the plugin that owns Resources/Icon128.png.
 * @param
 * Label Accessible name of the toolbar entry.
 * @param ToolTip Text shown while hovering over the logo.
 * @pre The
 * caller has resolved the plugin directory and scoped the current ToolMenus owner.
 * @return The registered menu
 * section for the caller to populate with actions.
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
