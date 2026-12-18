// Copyright (c) 2026 Nelaric Contributors
/** @file ModServiceNode.h
 * @brief Editor-only service calls expand to stable ModEnv functions
 * before cooking.
 */
#pragma once

#include "K2Node.h"
#include "K2Node_BaseAsyncTask.h"

#include "ModServiceNode.generated.h"

/// Internal bridge to the standard Blueprint async task compiler.
UCLASS()
class UModAsyncServiceNode final : public UK2Node_BaseAsyncTask
{
	GENERATED_BODY()

public:
	UModAsyncServiceNode(const FObjectInitializer& Initializer);
	void GetMenuActions(FBlueprintActionDatabaseRegistrar&) const override
	{
	}
};

/** @brief One action per method. Existing graphs retain their expected
 * signature across declaration changes.
 */
UCLASS()
class UModServiceNode final : public UK2Node
{
	GENERATED_BODY()

public:
	/// Published binding selected in the action menu.
	UPROPERTY()
	FString Service;

	/// Local method name.
	UPROPERTY()
	FString Method;

	/// Exact projection expected by the saved graph.
	UPROPERTY()
	FString Signature;

	/// Async calls are available only in event graphs.
	UPROPERTY()
	bool bAsync = false;

	void AllocateDefaultPins() override;
	void ExpandNode(FKismetCompilerContext& CompilerContext, UEdGraph* SourceGraph) override;
	FText GetNodeTitle(ENodeTitleType::Type TitleType) const override;
	FText GetMenuCategory() const override;
	void GetMenuActions(FBlueprintActionDatabaseRegistrar& Registrar) const override;
	FBlueprintNodeSignature GetSignature() const override;
	bool IsCompatibleWithGraph(const UEdGraph* TargetGraph) const override;
};

namespace Mod::Editor
{
struct FAuthorServices;

/** @brief Install Blueprint function options and refresh the action menu
 * when exchange files change.
 */
void RegisterServiceEditor();
/// Remove editor delegates before unloading the author tools.
void UnregisterServiceEditor();
/** @brief Read selected service methods and referenced calls from the
 * authored Blueprint.
 * @param Blueprint Compiled Blueprint from the author project.
 * @param ClassId Unique implementation ID stored in the Mod package.
 * @param Error Receives a diagnostic on failure.
 * @param Services Shared collection of offers and used dependencies.
 * @param bGameInstance True for an implementation shared across maps.
 * @return True when all selected functions and calls are valid.
 */
bool CollectBlueprintServices(const UBlueprint& Blueprint, const FString& ClassId, bool bGameInstance,
                              FAuthorServices& Services, FString& Error);
} // namespace Mod::Editor
