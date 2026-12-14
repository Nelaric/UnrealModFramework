// Copyright (c) 2026 Nelaric Contributors
/** @file ModBlueprintExportGraphSchema.h
 * @brief Controls editing of Blueprint export graphs.
 * @details Part of the BlueprintIntegration module.
 */
#pragma once

#include "EdGraphSchema_K2.h"

#include "ModBlueprintExportGraphSchema.generated.h"

/// Native K2 behavior with declaration-based Mod graph display names.
UCLASS(MinimalAPI)
class UModBlueprintExportGraphSchema final : public UEdGraphSchema_K2
{
	GENERATED_BODY()

public:
	/** @brief Binds the graph schema to its owning export declaration.
	 * @param Graph Graph supplied for the current operation.
	 * @return True on success, or false when the operation cannot complete.
	 */
	static bool BindToDeclaration(UEdGraph* Graph);
	/** @brief Supplies the editor with the declaration's graph display data.
	 * @param Graph Graph supplied for the current operation.
	 * @param DisplayInfo Editor display record updated for the graph.
	 */
	virtual void GetGraphDisplayInformation(const UEdGraph& Graph, FGraphDisplayInfo& DisplayInfo) const override;
};
