// Copyright (c) 2026 Nelaric Contributors
/** @file ModNiagaraContentSlot.h
 * @brief Typed Niagara bindings for the Bind Content Slot Blueprint node.
 */
#pragma once

#include "CoreMinimal.h"
#include "ModContentSlotLibrary.h"
#include "ModNiagaraContentSlot.generated.h"

class UNiagaraComponent;
class UNiagaraSystem;

/// Typed Blueprint access to UNiagaraSystem selections.
UCLASS(MinimalAPI, BlueprintType, Transient)
class UModNiagaraContentSlot final : public UModContentSlot
{
	GENERATED_BODY()

public:
	/** @brief Reads the current choice.
	 * @return The UNiagaraSystem value, or null if unavailable.
	 */
	UFUNCTION(BlueprintPure, Category = "Mod|Content Slots", meta = (DisplayName = "Get"))
	UNiagaraSystem* Get() const;

	/** @brief Reads the captured original.
	 * @return The UNiagaraSystem value, or null if unavailable.
	 */
	UFUNCTION(BlueprintPure, Category = "Mod|Content Slots", meta = (DisplayName = "Get Default"))
	UNiagaraSystem* GetDefault() const;

	/** @brief Reads the actual target value.
	 * @return The UNiagaraSystem value, or null if unavailable.
	 */
	UFUNCTION(BlueprintPure, Category = "Mod|Content Slots", meta = (DisplayName = "Get Applied"))
	UNiagaraSystem* GetApplied() const;
};

/// Deferred update carrying a UNiagaraSystem slot.
DECLARE_DYNAMIC_DELEGATE_OneParam(FOnModNiagaraSlotChanged, UModNiagaraContentSlot*, Slot);

/// Niagara targets share the same binding and callback rules.
UCLASS(MinimalAPI)
class UModNiagaraContentSlotLibrary final : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintCallable, Category = "Mod|Content Slots",
	          meta = (BlueprintInternalUseOnly = "true", ModSlotAsset = "Niagara System", ReturnDisplayName = "Slot",
	                  AutoCreateRefTerm = "OnChanged,OnChangedSimple", AdvancedDisplay = "OnChangedSimple"))
	/** @brief The Niagara system, preserving compatible user parameters.
	 * @param Target Live target in the game World.
	 * @param SlotId Public content key.
	 * @param OnChanged Optional callback with the returned slot.
	 * @param OnChangedSimple Alternative callback without arguments.
	 * @return Slot or null for invalid inputs or conflicting callbacks.
	 */
	static UModNiagaraContentSlot* CreateNiagaraSystemBinding(UNiagaraComponent* Target, FName SlotId,
	                                                          const FOnModNiagaraSlotChanged& OnChanged,
	                                                          const FOnModSlotUpdated& OnChangedSimple);
};
