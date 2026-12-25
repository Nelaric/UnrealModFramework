// Copyright (c) 2026 Nelaric Contributors
/** @file K2Node_BindContentSlot.h
 * @brief One Blueprint binding node with target-specific asset choices.
 */
#pragma once

#include "CoreMinimal.h"
#include "K2Node.h"
#include "K2Node_BindContentSlot.generated.h"

/// Selects a typed runtime call from the target and optional asset choice.
UCLASS(MinimalAPI)
class UK2Node_BindContentSlot final : public UK2Node
{
	GENERATED_BODY()

public:
	/** @brief Resolves the runtime function represented by the current pins.
	 * @return Typed binding function, or null for an invalid choice.
	 */
	MODCONVENIENCEEDITOR_API UFunction* GetBindingFunction() const;

	/** @brief Lists available asset choices for the target pin.
	 * @return Automatic selection followed by explicit alternatives.
	 */
	TArray<TSharedPtr<FName>> GetAssetChoices() const;

	/** @brief Finds the class that owns a selectable Blueprint member.
	 * @return Linked object class or the calling Blueprint skeleton.
	 */
	UClass* GetVariableOwnerClass() const;

public:
	/** @brief Creates a single action in the Blueprint menu.
	 * @param ActionRegistrar Menu being populated.
	 */
	void GetMenuActions(FBlueprintActionDatabaseRegistrar& ActionRegistrar) const override;
	/** @brief Groups the action with the other content slot operations.
	 * @return Content slot category.
	 */
	FText GetMenuCategory() const override;
	/** @brief Keeps the same title for every target.
	 * @param TitleType Requested representation.
	 * @return Binding node title.
	 */
	FText GetNodeTitle(ENodeTitleType::Type TitleType) const override;
	/** @brief Describes automatic writes and the optional callback.
	 * @return Brief usage instructions.
	 */
	FText GetTooltipText() const override;
	/// Starts with a member of the calling Blueprint.
	void AllocateDefaultPins() override;
	/** @brief Recovers the target and choice before restoring links.
	 * @param OldPins Previous signature and its values.
	 */
	void ReallocatePinsDuringReconstruction(TArray<UEdGraphPin*>& OldPins) override;
	/** @brief Infers the asset when a target is connected or disconnected.
	 * @param Pin Pin whose links changed.
	 */
	void NotifyPinConnectionListChanged(UEdGraphPin* Pin) override;
	/** @brief Updates typed pins when the user selects an alternative.
	 * @param Pin Pin whose value changed.
	 */
	void PinDefaultValueChanged(UEdGraphPin* Pin) override;
	/** @brief Emits the selected runtime binding during compilation.
	 * @param CompilerContext Active Blueprint compiler.
	 * @param SourceGraph Graph containing the node.
	 */
	void ExpandNode(FKismetCompilerContext& CompilerContext, UEdGraph* SourceGraph) override;

private:
	/** @brief Mirrors the selected function signature on the graph.
	 * @param Target Existing target pin or null for a new node.
	 * @param Choice Selected asset name or Auto.
	 */
	void CreateBindingPins(const UEdGraphPin* Target, FName Choice);
};
