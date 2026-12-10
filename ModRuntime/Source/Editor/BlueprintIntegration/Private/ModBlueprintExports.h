// Copyright (c) 2026 Nelaric Contributors
/** @file ModBlueprintExports.h
 * @brief Defines metadata attached to Blueprint export declarations.
 * @details Part of the BlueprintIntegration module.
 */
#pragma once

#include "Blueprint/BlueprintExtension.h"
#include "CoreMinimal.h"

#include "ModBlueprintExports.generated.h"

class FKismetCompilerContext;
class UBlueprint;
class UEdGraph;
class UScriptStruct;

/// One declaration owned by a Blueprint's Mod export extension.
UCLASS(Abstract, MinimalAPI)
class UModBlueprintExportEntry : public UObject
{
	GENERATED_BODY()

public:
	/// Records the entry GUID selected for the mod blueprint export entry.
	UPROPERTY()
	FGuid EntryGuid;

	/// Records the display name selected for the mod blueprint export entry.
	UPROPERTY(EditAnywhere, Category = "Mod Export")
	FString DisplayName;

	/// Description reported to the consumer of the mod blueprint export entry.
	UPROPERTY(EditAnywhere, Category = "Mod Export", meta = (MultiLine = true))
	FText Description;

	/// Records the export version selected for the mod blueprint export entry.
	UPROPERTY(EditAnywhere, Category = "Mod Export")
	FString ExportVersion;

	/** @brief Returns the export name associated with the mod blueprint export
	 * entry.
	 * @return Interned export name, or NAME_None when the name is too long.
	 */
	FName GetExportName() const;
	/** @brief Returns the export display name associated with the mod blueprint
	 * export entry.
	 * @return Text result for export display name.
	 */
	FText GetExportDisplayName() const;
	/** @brief Builds a tooltip from the name and optional description.
	 * @return Text result for export tooltip.
	 */
	FText GetExportTooltip() const;
	/** @brief Applies the graph names in the mod blueprint export entry.
	 * @param Graph Graph supplied for the current operation.
	 * @param SourceScope Source scope supplied for the current operation.
	 */
	void ApplyGraphNames(UEdGraph* Graph, const FString& SourceScope) const;
	/** @brief Returns the implementation graph associated with the mod blueprint
	 * export entry.
	 * @return Borrowed API or Hook graph, or nullptr when inapplicable.
	 */
	UEdGraph* GetImplementationGraph() const;
	/** @brief Reports whether the mod blueprint export entry can set display name.
	 * @param NewName New name supplied for the current operation.
	 * @param ErrorMessage Diagnostic text associated with the failure.
	 * @return True when the set display name condition holds.
	 */
	bool CanSetDisplayName(const FString& NewName, FText& ErrorMessage) const;
	/** @brief Sets the display name in the mod blueprint export entry.
	 * @param NewName New name supplied for the current operation.
	 * @param ErrorMessage Diagnostic text associated with the failure.
	 * @return True on success, or false when the operation cannot complete.
	 */
	bool SetDisplayName(const FString& NewName, FText& ErrorMessage);
	/** @brief Checks whether this declaration owns a persistent graph.
	 * @param Graph Graph supplied for the current operation.
	 * @return True when the graph condition holds.
	 */
	bool OwnsGraph(const UEdGraph* Graph) const;

	/** @brief Handles pre edit change for the mod blueprint export entry.
	 * @param PropertyAboutToChange Property about to change supplied for the
	 * current operation.
	 */
	virtual void PreEditChange(FProperty* PropertyAboutToChange) override;
	/** @brief Handles post edit change property for the mod blueprint export
	 * entry.
	 * @param PropertyChangedEvent Property changed event supplied for the current
	 * operation.
	 */
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;

private:
	/** @brief Records the previous display name selected for the mod blueprint
	 * export entry.
	 */
	FString PreviousDisplayName;
};

/// A callable API declaration with its own implementation graph.
UCLASS(MinimalAPI)
class UModBlueprintAPIExport final : public UModBlueprintExportEntry
{
	GENERATED_BODY()

public:
	/// Records the public name selected for the mod blueprint API export.
	UPROPERTY(EditAnywhere, Category = "API")
	FString PublicName;

	/// Records the scope selected for the mod blueprint API export.
	UPROPERTY(EditAnywhere, Category = "API", meta = (GetOptions = "GetScopes"))
	FString Scope;

	/// Records the thread selected for the mod blueprint API export.
	UPROPERTY(EditAnywhere, Category = "API", meta = (GetOptions = "GetThreads"))
	FString Thread;

	/// Collection of permissions tracked by the mod blueprint API export.
	UPROPERTY(EditAnywhere, Category = "API", meta = (GetOptions = "GetPermissions"))
	TArray<FString> Permissions;

	/// Records the implementation graph selected for the mod blueprint API export.
	UPROPERTY()
	TObjectPtr<UEdGraph> ImplementationGraph;

	/** @brief Returns the scopes associated with the mod blueprint API export.
	 * @return The scopes selected for the BlueprintIntegration module.
	 */
	UFUNCTION()
	TArray<FString> GetScopes() const;

	/** @brief Returns the threads associated with the mod blueprint API export.
	 * @return The threads selected for the BlueprintIntegration module.
	 */
	UFUNCTION()
	TArray<FString> GetThreads() const;

	/** @brief Returns the permissions associated with the mod blueprint API
	 * export.
	 * @return The permissions selected for the BlueprintIntegration module.
	 */
	UFUNCTION()
	TArray<FString> GetPermissions() const;
};

/// Supported Blueprint pin types for scalar extension contracts.
UENUM()
enum class EModBlueprintExtensionScalar : uint8
{
	/// Single-precision floating-point payload.
	Float,
	/// Double-precision floating-point payload.
	Double,
	/// Signed 32-bit integer payload.
	Int32,
	/// Signed 64-bit integer payload.
	Int64,
	/// Boolean payload.
	Bool,
	/// Unsigned byte payload.
	Byte,
};

/// An event declaration published through the Mod event bus.
UCLASS(MinimalAPI)
class UModBlueprintEventExport final : public UModBlueprintExportEntry
{
	GENERATED_BODY()

public:
	/// Records the payload type selected for the mod blueprint event export.
	UPROPERTY(EditAnywhere, Category = "Event")
	TObjectPtr<UScriptStruct> PayloadType;

	/// Records the object type selected for the mod blueprint event export.
	UPROPERTY(EditAnywhere, Category = "Event")
	TSubclassOf<UObject> ObjectType;

	/// Identifier used by the mod blueprint event export to match the object view.
	UPROPERTY(EditAnywhere, Category = "Event", meta = (EditCondition = "ObjectType != nullptr"))
	FName ObjectViewId;

	/// Records the source scope selected for the mod blueprint event export.
	UPROPERTY(EditAnywhere, Category = "Event", meta = (GetOptions = "GetSourceScopes"))
	FString SourceScope;

	/// Records the publish rule selected for the mod blueprint event export.
	UPROPERTY(EditAnywhere, Category = "Event", meta = (GetOptions = "GetPublishRules"))
	FString PublishRule;

	/** @brief Flag consulted when handling immediate unsubscribe in the mod
	 * blueprint event export.
	 */
	UPROPERTY(EditAnywhere, Category = "Event")
	bool bImmediateUnsubscribe = false;

	/** @brief Flag consulted when handling scalar payload in the mod blueprint
	 * event export.
	 */
	UPROPERTY(EditAnywhere, Category = "Event")
	bool bScalarPayload = false;

	/// Records the scalar selected for the mod blueprint event export.
	UPROPERTY(EditAnywhere, Category = "Event", meta = (EditCondition = "bScalarPayload"))
	EModBlueprintExtensionScalar Scalar = EModBlueprintExtensionScalar::Float;

	/** @brief Records the subscribe permission selected for the mod blueprint
	 * event export.
	 */
	UPROPERTY(EditAnywhere, Category = "Event")
	FName SubscribePermission;

	/** @brief Flag consulted when handling authority only in the mod blueprint
	 * event export.
	 */
	UPROPERTY(EditAnywhere, Category = "Event")
	bool bAuthorityOnly = true;

	/** @brief Returns the source scopes associated with the mod blueprint event
	 * export.
	 * @return The source scopes selected for the BlueprintIntegration module.
	 */
	UFUNCTION()
	TArray<FString> GetSourceScopes() const;

	/** @brief Returns the publish rules associated with the mod blueprint event
	 * export.
	 * @return The publish rules selected for the BlueprintIntegration module.
	 */
	UFUNCTION()
	TArray<FString> GetPublishRules() const;
};

/// Stages that a Hook declaration can open to Mod handlers.
UENUM()
enum class EModBlueprintHookStage : uint8
{
	/// Runs before the underlying operation.
	Pre,
	/// Runs in place of or around the underlying operation.
	On,
	/// Runs after a successful operation.
	Post,
};

/// Operations that require an explicit grant on a Hook declaration.
UENUM()
enum class EModBlueprintHookOperation : uint8
{
	/// Offers replacement input values during Pre.
	ModifyInputs UMETA(ToolTip = "Pre: Modify the inputs permitted by this Hook."),
	/// Stops the original operation during Pre.
	Cancel UMETA(ToolTip = "Pre: Cancel the operation before it executes."),
	/// Runs the original operation through a continuation during On.
	Wrap UMETA(ToolTip = "On: Wrap execution with a continuation."),
	/// Supplies a replacement for the original operation during On.
	Replace UMETA(ToolTip = "On: Replace the original implementation."),
	/// Offers a replacement result during Post.
	ModifyResult UMETA(ToolTip = "Post: Modify the result permitted by this Hook."),
};

/// A Hook declaration with a typed context and original behavior graph.
UCLASS(MinimalAPI)
class UModBlueprintHookExport final : public UModBlueprintExportEntry
{
	GENERATED_BODY()

public:
	/// Records the context type selected for the mod blueprint hook export.
	UPROPERTY(EditAnywhere, Category = "Hook")
	TObjectPtr<UScriptStruct> ContextType;

	/// Records the object type selected for the mod blueprint hook export.
	UPROPERTY(EditAnywhere, Category = "Hook")
	TSubclassOf<UObject> ObjectType;

	/// Identifier used by the mod blueprint hook export to match the object view.
	UPROPERTY(EditAnywhere, Category = "Hook", meta = (EditCondition = "ObjectType != nullptr"))
	FName ObjectViewId;

	/// Records the scalar selected for the mod blueprint hook export.
	UPROPERTY(EditAnywhere, Category = "Hook")
	EModBlueprintExtensionScalar Scalar = EModBlueprintExtensionScalar::Float;

	/// Collection of allowed stages tracked by the mod blueprint hook export.
	UPROPERTY(EditAnywhere, Category = "Hook")
	TArray<EModBlueprintHookStage> AllowedStages;

	/// Collection of allowed operations tracked by the mod blueprint hook export.
	UPROPERTY(EditAnywhere, Category = "Hook")
	TArray<EModBlueprintHookOperation> AllowedOperations;

	/// Records the permission selected for the mod blueprint hook export.
	UPROPERTY(EditAnywhere, Category = "Hook")
	FName Permission;

	/** @brief Flag consulted when handling authority only in the mod blueprint
	 * hook export.
	 */
	UPROPERTY(EditAnywhere, Category = "Hook")
	bool bAuthorityOnly = true;

	/// Records the original graph selected for the mod blueprint hook export.
	UPROPERTY()
	TObjectPtr<UEdGraph> OriginalGraph;
};

/// Editor-owned declarations serialized inside a Blueprint asset.
UCLASS(MinimalAPI)
class UModBlueprintExports final : public UBlueprintExtension
{
	GENERATED_BODY()

public:
	/// Retains a previously published identity.
	UPROPERTY()
	FString StableTypeId;

	/// Selects an owner when runtime module ownership is ambiguous.
	UPROPERTY()
	FName OwnerModule;

	/// Collection of ap is tracked by the mod blueprint exports.
	UPROPERTY()
	TArray<TObjectPtr<UModBlueprintAPIExport>> APIs;

	/// Collection of events tracked by the mod blueprint exports.
	UPROPERTY()
	TArray<TObjectPtr<UModBlueprintEventExport>> Events;

	/// Collection of hooks tracked by the mod blueprint exports.
	UPROPERTY()
	TArray<TObjectPtr<UModBlueprintHookExport>> Hooks;

	/** @brief Looks up the blueprint used by the BlueprintIntegration module.
	 * @param Blueprint Blueprint supplied for the current operation.
	 * @return Existing export metadata, or nullptr when none is attached.
	 */
	static UModBlueprintExports* Find(const UBlueprint* Blueprint);
	/** @brief Looks up the or add used by the mod blueprint exports.
	 * @param Blueprint Blueprint supplied for the current operation.
	 * @return Existing or newly attached exports, or nullptr on failure.
	 */
	static UModBlueprintExports* FindOrAdd(UBlueprint* Blueprint);
	/** @brief Updates the Blueprint search data after its exports change.
	 * @param Blueprint Blueprint supplied for the current operation.
	 */
	static void RefreshSearchIndex(UBlueprint* Blueprint);
	/** @brief Checks graph support and whether the requested name is available.
	 * @param Blueprint Blueprint supplied for the current operation.
	 * @param EntryClass Entry class supplied for the current operation.
	 * @param DisplayName Display name supplied for the current operation.
	 * @param ErrorMessage Diagnostic text associated with the failure.
	 * @return True when the add entry condition holds.
	 */
	static bool CanAddEntry(const UBlueprint* Blueprint, TSubclassOf<UModBlueprintExportEntry> EntryClass,
	                        const FString& DisplayName, FText& ErrorMessage);

	/** @brief Adds the API in the mod blueprint exports.
	 * @param Blueprint Blueprint supplied for the current operation.
	 * @param DisplayName Display name supplied for the current operation.
	 * @param ErrorMessage Diagnostic text associated with the failure.
	 * @return New API declaration, or nullptr when it could not be added.
	 */
	UModBlueprintAPIExport* AddAPI(UBlueprint* Blueprint, const FString& DisplayName, FText& ErrorMessage);
	/** @brief Adds the event in the mod blueprint exports.
	 * @param Blueprint Blueprint supplied for the current operation.
	 * @param DisplayName Display name supplied for the current operation.
	 * @param ErrorMessage Diagnostic text associated with the failure.
	 * @return New Event declaration, or nullptr when it could not be added.
	 */
	UModBlueprintEventExport* AddEvent(UBlueprint* Blueprint, const FString& DisplayName, FText& ErrorMessage);
	/** @brief Adds the hook in the mod blueprint exports.
	 * @param Blueprint Blueprint supplied for the current operation.
	 * @param DisplayName Display name supplied for the current operation.
	 * @param ErrorMessage Diagnostic text associated with the failure.
	 * @return New Hook declaration, or nullptr when it could not be added.
	 */
	UModBlueprintHookExport* AddHook(UBlueprint* Blueprint, const FString& DisplayName, FText& ErrorMessage);
	/** @brief Removes the entry in the mod blueprint exports.
	 * @param Blueprint Blueprint supplied for the current operation.
	 * @param Entry Mod blueprint export entry supplied to the mod blueprint
	 * exports.
	 */
	void RemoveEntry(UBlueprint* Blueprint, UModBlueprintExportEntry* Entry);

	/** @brief Returns the all graphs associated with the mod blueprint exports.
	 * @param Graphs List to which the declaration-owned graphs are added.
	 */
	virtual void GetAllGraphs(TArray<UEdGraph*>& Graphs) const override;

private:
	/** @brief Adds declaration graphs to the current compiler context.
	 * @param CompilerContext Compiler context supplied for the current operation.
	 */
	virtual void HandleGenerateFunctionGraphs(FKismetCompilerContext* CompilerContext) override;
	/** @brief Returns the handle gather search data associated with the mod
	 * blueprint exports.
	 * @param OwningBlueprint Owning blueprint supplied for the current operation.
	 * @return Search data result for handle gather search data.
	 */
	virtual FSearchData HandleGatherSearchData(const UBlueprint* OwningBlueprint) const override;
};
