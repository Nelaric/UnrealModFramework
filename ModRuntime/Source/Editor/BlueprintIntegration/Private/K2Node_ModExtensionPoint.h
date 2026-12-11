// Copyright (c) 2026 Nelaric Contributors
/** @file K2Node_ModExtensionPoint.h
 * @brief Defines the K2 node for authored Mod extension points.
 * @details Part of the BlueprintIntegration module.
 */
#pragma once

#include "K2Node.h"

#include "K2Node_ModExtensionPoint.generated.h"

class UModBlueprintExportEntry;

/// Compiles an authored Hook or Event node into generated dispatch.
UCLASS(MinimalAPI)
class UK2Node_ModExtensionPoint final : public UK2Node
{
	GENERATED_BODY()

public:
	/// Saved GUID of the export declaration this node represents.
	UPROPERTY()
	FGuid Declaration;

	/// Flag consulted when handling hook in the K2 node mod extension point.
	UPROPERTY()
	bool bHook = false;

	/// Allocates execution and payload pins for the selected export.
	void AllocateDefaultPins() override;
	/** @brief Formats the Hook or Event name for the requested title context.
	 * @param TitleType Editor context that selects the title form.
	 * @return Localized title, optionally including the authored export name.
	 */
	FText GetNodeTitle(ENodeTitleType::Type TitleType) const override;
	/** @brief Returns the menu category associated with the K2 node mod extension
	 * point.
	 * @return The Mod extension category in the Blueprint action menu.
	 */
	FText GetMenuCategory() const override;
	/** @brief Registers the node actions available to the Blueprint editor.
	 * @param Registrar Registrar supplied for the current operation.
	 */
	void GetMenuActions(FBlueprintActionDatabaseRegistrar& Registrar) const override;
	/** @brief Expands the node into the generated calls used by the Blueprint.
	 * @param Compiler Compiler supplied for the current operation.
	 * @param Graph Blueprint graph into which the node is expanded.
	 */
	void ExpandNode(FKismetCompilerContext& Compiler, UEdGraph* Graph) override;
	/** @brief Reports whether the current value is compatible with graph.
	 * @param Graph Graph supplied for the current operation.
	 * @return True for compatible non-macro graphs.
	 */
	bool IsCompatibleWithGraph(const UEdGraph* Graph) const override;
	/** @brief Reports whether the current value is node pure.
	 * @return False because dispatch is entered through an execution pin.
	 */
	bool IsNodePure() const override
	{
		return false;
	}
	/** @brief Resolves the saved declaration in the owning Blueprint.
	 * @param Blueprint Blueprint supplied for the current operation.
	 * @return Borrowed declaration, or nullptr when the Blueprint lacks it.
	 */
	const UModBlueprintExportEntry* FindDeclaration(const UBlueprint& Blueprint) const;
};
