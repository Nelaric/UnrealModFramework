// Copyright (c) 2026 Nelaric Contributors
/** @file SModBlueprintExportPanel.h
 * @brief Hosts the Editor controls for authoring Blueprint exports.
 * @details Part of the BlueprintIntegration module.
 */
#pragma once

#include "CoreMinimal.h"
#include "EditorUndoClient.h"
#include "Widgets/SCompoundWidget.h"

class FBlueprintEditor;
class FMenuBuilder;
class FUICommandList;
class SGraphActionMenu;
class SSearchBox;
class STextEntryPopup;
class UBlueprint;
class UEdGraph;
class UModBlueprintExportEntry;
struct FCreateWidgetForActionData;
struct FEdGraphSchemaAction;
struct FGraphActionListBuilderBase;
struct FGraphActionNode;
struct FPropertyChangedEvent;

/// Blueprint Mod declarations using the native My Blueprint layout.
class SModBlueprintExportPanel final : public SCompoundWidget, public FSelfRegisteringEditorUndoClient
{
public:
	/// Slate arguments supplied when constructing the export panel.
	SLATE_BEGIN_ARGS(SModBlueprintExportPanel)
	{
	}
	SLATE_END_ARGS()

	/// Removes Editor bindings held by the export panel.
	virtual ~SModBlueprintExportPanel() override;
	/** @brief Builds the Slate controls and binds the export selection.
	 * @param InArgs In args supplied for the current operation.
	 * @param InEditor In editor supplied for the current operation.
	 */
	void Construct(const FArguments& InArgs, TWeakPtr<FBlueprintEditor> InEditor);
	/** @brief Handles tick for the s mod blueprint export panel.
	 * @param AllottedGeometry Allotted geometry supplied for the current
	 * operation.
	 * @param CurrentTime Current time supplied for the current operation.
	 * @param DeltaTime Delta time supplied for the current operation.
	 */
	virtual void Tick(const FGeometry& AllottedGeometry, double CurrentTime, float DeltaTime) override;
	/** @brief Handles the key down notification for the s mod blueprint export
	 * panel.
	 * @param MyGeometry My geometry supplied for the current operation.
	 * @param KeyEvent Key event supplied for the current operation.
	 * @return Reply result for on key down.
	 */
	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& KeyEvent) override;
	/** @brief Reports whether the s mod blueprint export panel supports keyboard
	 * focus.
	 * @return True when the keyboard focus condition holds.
	 */
	virtual bool SupportsKeyboardFocus() const override
	{
		return true;
	}
	/** @brief Handles post undo for the s mod blueprint export panel.
	 * @param bSuccess Whether to apply the success behavior.
	 */
	virtual void PostUndo(bool bSuccess) override;
	/** @brief Handles post redo for the s mod blueprint export panel.
	 * @param bSuccess Whether to apply the success behavior.
	 */
	virtual void PostRedo(bool bSuccess) override;

private:
	/// Values used to distinguish export kind in the BlueprintIntegration module.
	enum class EExportKind : int32
	{
		/// An authored API shown in the callable export section.
		API = 1,
		/// An event shown in the published export section.
		Event,
		/// A Hook shown in the extension point section.
		Hook,
	};

	/** @brief Returns the blueprint associated with the s mod blueprint export
	 * panel.
	 * @return The edited Blueprint, or nullptr if the Editor was closed.
	 */
	UBlueprint* GetBlueprint() const;
	/** @brief Reports whether the s mod blueprint export panel can edit.
	 * @return True when the Editor is alive and in editing mode.
	 */
	bool CanEdit() const;
	/** @brief Reports whether the s mod blueprint export panel can create.
	 * @param Kind Kind supplied for the current operation.
	 * @return True when the create condition holds.
	 */
	bool CanCreate(EExportKind Kind) const;
	/** @brief Checks if the entry still belongs to the edited Blueprint.
	 * @param Entry Mod blueprint export entry supplied to the s mod blueprint
	 * export panel.
	 * @return True when the entry in blueprint condition holds.
	 */
	bool IsEntryInBlueprint(const UModBlueprintExportEntry* Entry) const;
	/** @brief Reports whether the s mod blueprint export panel can edit selected
	 * entry.
	 * @return True when the edit selected entry condition holds.
	 */
	bool CanEditSelectedEntry() const;
	/** @brief Reports whether the s mod blueprint export panel can open selected
	 * graph.
	 * @return True when selection resolves to an attached export graph.
	 */
	bool CanOpenSelectedGraph() const;
	/** @brief Returns the create tooltip associated with the s mod blueprint
	 * export panel.
	 * @param Kind Kind supplied for the current operation.
	 * @param Title Title supplied for the current operation.
	 * @return Text result for create tooltip.
	 */
	FText GetCreateTooltip(EExportKind Kind, FText Title) const;
	/** @brief Adds the entry in the s mod blueprint export panel.
	 * @param Kind Kind supplied for the current operation.
	 * @return Reply result for add entry.
	 */
	FReply AddEntry(EExportKind Kind);
	/** @brief Adds the entry from menu in the s mod blueprint export panel.
	 * @param Kind Kind supplied for the current operation.
	 */
	void AddEntryFromMenu(EExportKind Kind);
	/** @brief Creates the named entry for the s mod blueprint export panel.
	 * @param Name Name supplied for the current operation.
	 * @param CommitType Commit type supplied for the current operation.
	 * @param Kind Kind supplied for the current operation.
	 */
	void CreateNamedEntry(const FText& Name, ETextCommit::Type CommitType, EExportKind Kind);
	/** @brief Verifies the new entry name for the s mod blueprint export panel.
	 * @param Name Name supplied for the current operation.
	 * @param ErrorMessage Diagnostic text associated with the failure.
	 * @param Kind Kind supplied for the current operation.
	 * @return Whether the s mod blueprint export panel accepted the requested
	 * operation.
	 */
	bool VerifyNewEntryName(const FText& Name, FText& ErrorMessage, EExportKind Kind) const;
	/** @brief Returns the entry class associated with the s mod blueprint export
	 * panel.
	 * @param Kind Kind supplied for the current operation.
	 * @return The entry class, or nullptr if unavailable.
	 */
	static UClass* GetEntryClass(EExportKind Kind);
	/** @brief Selects the entry for the s mod blueprint export panel.
	 * @param Entry Mod blueprint export entry supplied to the s mod blueprint
	 * export panel.
	 */
	void SelectEntry(TWeakObjectPtr<UModBlueprintExportEntry> Entry);
	/// Clears the entry selection in the s mod blueprint export panel.
	void ClearEntrySelection();
	/// Removes the selected entry in the s mod blueprint export panel.
	void RemoveSelectedEntry();
	/// Handles rename selected entry for the s mod blueprint export panel.
	void RenameSelectedEntry();
	/// Opens the selected entry graph used by the s mod blueprint export panel.
	void OpenSelectedEntryGraph();
	/** @brief Handles rename entry for the s mod blueprint export panel.
	 * @param NewText New text supplied for the current operation.
	 * @param CommitType Commit type supplied for the current operation.
	 * @param Entry Mod blueprint export entry supplied to the s mod blueprint
	 * export panel.
	 */
	void RenameEntry(const FText& NewText, ETextCommit::Type CommitType,
	                 TWeakObjectPtr<UModBlueprintExportEntry> Entry);
	/** @brief Verifies the entry name for the s mod blueprint export panel.
	 * @param NewText New text supplied for the current operation.
	 * @param ErrorMessage Diagnostic text associated with the failure.
	 * @param Entry Mod blueprint export entry supplied to the s mod blueprint
	 * export panel.
	 * @return Whether the s mod blueprint export panel accepted the requested
	 * operation.
	 */
	bool VerifyEntryName(const FText& NewText, FText& ErrorMessage,
	                     TWeakObjectPtr<UModBlueprintExportEntry> Entry) const;
	/** @brief Handles the object property changed notification for the s mod
	 * blueprint export panel.
	 * @param Object Object supplied for the current operation.
	 * @param Change Change supplied for the current operation.
	 */
	void OnObjectPropertyChanged(UObject* Object, FPropertyChangedEvent& Change);
	/** @brief Handles the blueprint changed notification for the s mod blueprint
	 * export panel.
	 * @param Blueprint Blueprint supplied for the current operation.
	 */
	void OnBlueprintChanged(UBlueprint* Blueprint);
	/** @brief Refreshes displayed declarations after an Editor transaction.
	 * @param bSuccess Whether to apply the success behavior.
	 */
	void RefreshAfterTransaction(bool bSuccess);
	/// Handles rebuild rows for the s mod blueprint export panel.
	void RebuildRows();
	/** @brief Collects the all actions for the s mod blueprint export panel.
	 * @param Actions Actions supplied for the current operation.
	 */
	void CollectAllActions(FGraphActionListBuilderBase& Actions);
	/** @brief Collects the static sections for the s mod blueprint export panel.
	 * @param Sections Sections supplied for the current operation.
	 */
	void CollectStaticSections(TArray<int32>& Sections);
	/** @brief Returns the section title associated with the s mod blueprint export
	 * panel.
	 * @param SectionId Identifier used to select the section.
	 * @return Text result for section title.
	 */
	FText GetSectionTitle(int32 SectionId) const;
	/** @brief Returns the section widget associated with the s mod blueprint
	 * export panel.
	 * @param RowWidget Row widget supplied for the current operation.
	 * @param SectionId Identifier used to select the section.
	 * @return Shared ref result for section widget.
	 */
	TSharedRef<SWidget> GetSectionWidget(TSharedRef<SWidget> RowWidget, int32 SectionId);
	/** @brief Creates the action widget for the s mod blueprint export panel.
	 * @param CreateData Create data supplied for the current operation.
	 * @return Shared ref result for action widget.
	 */
	TSharedRef<SWidget> CreateActionWidget(FCreateWidgetForActionData* const CreateData);
	/** @brief Reports whether the s mod blueprint export panel can rename action.
	 * @param Node Node supplied for the current operation.
	 * @return True when the rename action condition holds.
	 */
	bool CanRenameAction(TWeakPtr<FGraphActionNode> Node) const;
	/** @brief Returns the action matches name associated with the s mod blueprint
	 * export panel.
	 * @param Action Action supplied for the current operation.
	 * @param Name Name supplied for the current operation.
	 * @return Whether the s mod blueprint export panel accepted the requested
	 * operation.
	 */
	bool ActionMatchesName(FEdGraphSchemaAction* Action, const FName& Name) const;
	/** @brief Handles the action selected notification for the s mod blueprint
	 * export panel.
	 * @param Actions Actions supplied for the current operation.
	 * @param SelectInfo Select info supplied for the current operation.
	 */
	void OnActionSelected(const TArray<TSharedPtr<FEdGraphSchemaAction>>& Actions, ESelectInfo::Type SelectInfo);
	/** @brief Handles the action double clicked notification for the s mod
	 * blueprint export panel.
	 * @param Actions Actions supplied for the current operation.
	 */
	void OnActionDoubleClicked(const TArray<TSharedPtr<FEdGraphSchemaAction>>& Actions);
	/** @brief Handles the filter text changed notification for the s mod blueprint
	 * export panel.
	 * @param Text Text supplied for the current operation.
	 */
	void OnFilterTextChanged(const FText& Text);
	/** @brief Returns the filter text associated with the s mod blueprint export
	 * panel.
	 * @return Current filter text, or an empty value without a filter box.
	 */
	FText GetFilterText() const;
	/** @brief Creates the add menu for the s mod blueprint export panel.
	 * @return Shared ref result for add menu.
	 */
	TSharedRef<SWidget> CreateAddMenu();
	/** @brief Builds the add menu used by the s mod blueprint export panel.
	 * @param Menu Menu supplied for the current operation.
	 */
	void BuildAddMenu(FMenuBuilder& Menu);
	/** @brief Creates the view options menu for the s mod blueprint export panel.
	 * @return Shared ref result for view options menu.
	 */
	TSharedRef<SWidget> CreateViewOptionsMenu();
	/// Handles toggle empty sections for the s mod blueprint export panel.
	void ToggleEmptySections();
	/** @brief Reports whether the current value is showing empty sections.
	 * @return True when the showing empty sections condition holds.
	 */
	bool IsShowingEmptySections() const;
	/** @brief Handles the context menu opening notification for the s mod
	 * blueprint export panel.
	 * @return S widget result for on context menu opening.
	 */
	TSharedPtr<SWidget> OnContextMenuOpening();
	/** @brief Applies one expansion state to each export section.
	 * @param bExpanded Whether to apply the expanded behavior.
	 */
	void SetAllSectionsExpanded(bool bExpanded);
	/** @brief Returns the entry graph associated with the s mod blueprint export
	 * panel.
	 * @param Entry Mod blueprint export entry supplied to the s mod blueprint
	 * export panel.
	 * @return Borrowed declaration graph, or nullptr if it cannot be bound.
	 */
	static UEdGraph* GetEntryGraph(const UModBlueprintExportEntry* Entry);

	/// Records the editor selected for the s mod blueprint export panel.
	TWeakPtr<FBlueprintEditor> Editor;
	/** @brief Weak Unreal object reference for the selected entry in the s mod
	 * blueprint export panel.
	 */
	TWeakObjectPtr<UModBlueprintExportEntry> SelectedEntry;
	/// Shared command list state used by the s mod blueprint export panel.
	TSharedPtr<FUICommandList> CommandList;
	/// Shared filter box state used by the s mod blueprint export panel.
	TSharedPtr<SSearchBox> FilterBox;
	/// Shared graph action menu state used by the s mod blueprint export panel.
	TSharedPtr<SGraphActionMenu> GraphActionMenu;
	/// Records the new entry popup selected for the s mod blueprint export panel.
	TWeakPtr<STextEntryPopup> NewEntryPopup;
	/** @brief Flag consulted when handling show empty sections in the s mod
	 * blueprint export panel.
	 */
	bool bShowEmptySections = true;
	/** @brief Flag consulted when handling needs refresh in the s mod blueprint
	 * export panel.
	 */
	bool bNeedsRefresh = false;
};
