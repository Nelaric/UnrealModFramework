// Copyright (c) 2026 Nelaric Contributors
/** @file ModContentSlotLibrary.h
 * @brief One-step Blueprint bindings for common UE asset properties.
 */
#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "ModContentSlotObjects.h"
#include "ModContentSlotLibrary.generated.h"

class UAudioComponent;
class UDecalComponent;
class UImage;
class UMaterialInstanceDynamic;
class UMeshComponent;
class UNiagaraComponent;
class UParticleSystemComponent;
class USkeletalMeshComponent;
class UStaticMeshComponent;

/// Optional game-thread notification without arguments.
DECLARE_DYNAMIC_DELEGATE(FOnModSlotUpdated);

/// Deferred update carrying a USkeletalMesh slot.
DECLARE_DYNAMIC_DELEGATE_OneParam(FOnModSkeletalMeshSlotChanged, UModSkeletalMeshContentSlot*, Slot);

/// Deferred update carrying a UStaticMesh slot.
DECLARE_DYNAMIC_DELEGATE_OneParam(FOnModStaticMeshSlotChanged, UModStaticMeshContentSlot*, Slot);

/// Deferred update carrying a UAnimationAsset slot.
DECLARE_DYNAMIC_DELEGATE_OneParam(FOnModAnimationSlotChanged, UModAnimationContentSlot*, Slot);

/// Deferred update carrying a UMaterialInterface slot.
DECLARE_DYNAMIC_DELEGATE_OneParam(FOnModMaterialSlotChanged, UModMaterialContentSlot*, Slot);

/// Deferred update carrying a UTexture slot.
DECLARE_DYNAMIC_DELEGATE_OneParam(FOnModTextureSlotChanged, UModTextureContentSlot*, Slot);

/// Deferred update carrying a UTexture2D slot.
DECLARE_DYNAMIC_DELEGATE_OneParam(FOnModTexture2DSlotChanged, UModTexture2DContentSlot*, Slot);

/// Deferred update carrying a USoundBase slot.
DECLARE_DYNAMIC_DELEGATE_OneParam(FOnModSoundSlotChanged, UModSoundContentSlot*, Slot);

/// Deferred update carrying a UNiagaraSystem slot.
DECLARE_DYNAMIC_DELEGATE_OneParam(FOnModNiagaraSlotChanged, UModNiagaraContentSlot*, Slot);

/// Deferred update carrying a UParticleSystem slot.
DECLARE_DYNAMIC_DELEGATE_OneParam(FOnModParticleSystemSlotChanged, UModParticleSystemContentSlot*, Slot);

/// Deferred update carrying a UObject slot.
DECLARE_DYNAMIC_DELEGATE_OneParam(FOnModObjectSlotChanged, UModObjectContentSlot*, Slot);

/** @brief Binds assets to targets on the game thread.
 * @details Leave both events unconnected for automatic application.
 * Connect exactly one to handle changes manually. Initial events are
 * deferred until the caller can store the returned object.
 */
UCLASS(MinimalAPI)
class UModContentSlotLibrary final : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** @brief The skeletal mesh rendered by a character or other mesh component.
	 * @param Target Live target in the game World.
	 * @param SlotId Public content key.
	 * @param OnChanged Optional callback with the returned slot.
	 * @param OnChangedSimple Alternative callback without arguments.
	 * @return Slot or null for invalid inputs or conflicting callbacks.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Content Slots",
	          meta = (DisplayName = "Bind Skeletal Mesh Content Slot", ReturnDisplayName = "Slot",
	                  AutoCreateRefTerm = "OnChanged,OnChangedSimple", AdvancedDisplay = "OnChangedSimple"))
	static UModSkeletalMeshContentSlot* BindSkeletalMeshContentSlot(USkeletalMeshComponent* Target, FName SlotId,
	                                                                const FOnModSkeletalMeshSlotChanged& OnChanged,
	                                                                const FOnModSlotUpdated& OnChangedSimple);

	/** @brief The static mesh on a movable component.
	 * @param Target Live target in the game World.
	 * @param SlotId Public content key.
	 * @param OnChanged Optional callback with the returned slot.
	 * @param OnChangedSimple Alternative callback without arguments.
	 * @return Slot or null for invalid inputs or conflicting callbacks.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Content Slots",
	          meta = (DisplayName = "Bind Static Mesh Content Slot", ReturnDisplayName = "Slot",
	                  AutoCreateRefTerm = "OnChanged,OnChangedSimple", AdvancedDisplay = "OnChangedSimple"))
	static UModStaticMeshContentSlot* BindStaticMeshContentSlot(UStaticMeshComponent* Target, FName SlotId,
	                                                            const FOnModStaticMeshSlotChanged& OnChanged,
	                                                            const FOnModSlotUpdated& OnChangedSimple);

	/** @brief The current animation of a single-node player.
	 * @param Target Live target in the game World.
	 * @param SlotId Public content key.
	 * @param OnChanged Optional callback with the returned slot.
	 * @param OnChangedSimple Alternative callback without arguments.
	 * @return Slot or null for invalid inputs or conflicting callbacks.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Content Slots",
	          meta = (DisplayName = "Bind Animation Content Slot", ReturnDisplayName = "Slot",
	                  AutoCreateRefTerm = "OnChanged,OnChangedSimple", AdvancedDisplay = "OnChangedSimple"))
	static UModAnimationContentSlot* BindAnimationContentSlot(USkeletalMeshComponent* Target, FName SlotId,
	                                                          const FOnModAnimationSlotChanged& OnChanged,
	                                                          const FOnModSlotUpdated& OnChangedSimple);

	/** @brief A material selected by element index.
	 * @param Target Live target in the game World.
	 * @param ElementIndex Zero-based material element.
	 * @param SlotId Public content key.
	 * @param OnChanged Optional callback with the returned slot.
	 * @param OnChangedSimple Alternative callback without arguments.
	 * @return Slot or null for invalid inputs or conflicting callbacks.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Content Slots",
	          meta = (DisplayName = "Bind Material Content Slot", ReturnDisplayName = "Slot",
	                  AutoCreateRefTerm = "OnChanged,OnChangedSimple", AdvancedDisplay = "OnChangedSimple"))
	static UModMaterialContentSlot* BindMaterialContentSlot(UMeshComponent* Target, int32 ElementIndex, FName SlotId,
	                                                        const FOnModMaterialSlotChanged& OnChanged,
	                                                        const FOnModSlotUpdated& OnChangedSimple);

	/** @brief A material located by slot name even after a mesh change.
	 * @param Target Live target in the game World.
	 * @param MaterialSlot Name of the material slot on the mesh.
	 * @param SlotId Public content key.
	 * @param OnChanged Optional callback with the returned slot.
	 * @param OnChangedSimple Alternative callback without arguments.
	 * @return Slot or null for invalid inputs or conflicting callbacks.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Content Slots",
	          meta = (DisplayName = "Bind Material by Name Content Slot", ReturnDisplayName = "Slot",
	                  AutoCreateRefTerm = "OnChanged,OnChangedSimple", AdvancedDisplay = "OnChangedSimple"))
	static UModMaterialContentSlot* BindMaterialByNameContentSlot(UMeshComponent* Target, FName MaterialSlot,
	                                                              FName SlotId,
	                                                              const FOnModMaterialSlotChanged& OnChanged,
	                                                              const FOnModSlotUpdated& OnChangedSimple);

	/** @brief The surface material of a decal.
	 * @param Target Live target in the game World.
	 * @param SlotId Public content key.
	 * @param OnChanged Optional callback with the returned slot.
	 * @param OnChangedSimple Alternative callback without arguments.
	 * @return Slot or null for invalid inputs or conflicting callbacks.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Content Slots",
	          meta = (DisplayName = "Bind Decal Material Content Slot", ReturnDisplayName = "Slot",
	                  AutoCreateRefTerm = "OnChanged,OnChangedSimple", AdvancedDisplay = "OnChangedSimple"))
	static UModMaterialContentSlot* BindDecalMaterialContentSlot(UDecalComponent* Target, FName SlotId,
	                                                             const FOnModMaterialSlotChanged& OnChanged,
	                                                             const FOnModSlotUpdated& OnChangedSimple);

	/** @brief A named texture on an existing dynamic material.
	 * @param Target Live target in the game World.
	 * @param ParameterName Texture parameter declared by the material.
	 * @param SlotId Public content key.
	 * @param OnChanged Optional callback with the returned slot.
	 * @param OnChangedSimple Alternative callback without arguments.
	 * @return Slot or null for invalid inputs or conflicting callbacks.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Content Slots",
	          meta = (DisplayName = "Bind Texture Parameter Content Slot", ReturnDisplayName = "Slot",
	                  AutoCreateRefTerm = "OnChanged,OnChangedSimple", AdvancedDisplay = "OnChangedSimple"))
	static UModTextureContentSlot* BindTextureParameterContentSlot(UMaterialInstanceDynamic* Target,
	                                                               FName ParameterName, FName SlotId,
	                                                               const FOnModTextureSlotChanged& OnChanged,
	                                                               const FOnModSlotUpdated& OnChangedSimple);

	/** @brief The sound assigned to an audio component.
	 * @param Target Live target in the game World.
	 * @param SlotId Public content key.
	 * @param OnChanged Optional callback with the returned slot.
	 * @param OnChangedSimple Alternative callback without arguments.
	 * @return Slot or null for invalid inputs or conflicting callbacks.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Content Slots",
	          meta = (DisplayName = "Bind Sound Content Slot", ReturnDisplayName = "Slot",
	                  AutoCreateRefTerm = "OnChanged,OnChangedSimple", AdvancedDisplay = "OnChangedSimple"))
	static UModSoundContentSlot* BindSoundContentSlot(UAudioComponent* Target, FName SlotId,
	                                                  const FOnModSoundSlotChanged& OnChanged,
	                                                  const FOnModSlotUpdated& OnChangedSimple);

	/** @brief The Niagara system, preserving compatible user parameters.
	 * @param Target Live target in the game World.
	 * @param SlotId Public content key.
	 * @param OnChanged Optional callback with the returned slot.
	 * @param OnChangedSimple Alternative callback without arguments.
	 * @return Slot or null for invalid inputs or conflicting callbacks.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Content Slots",
	          meta = (DisplayName = "Bind Niagara System Content Slot", ReturnDisplayName = "Slot",
	                  AutoCreateRefTerm = "OnChanged,OnChangedSimple", AdvancedDisplay = "OnChangedSimple"))
	static UModNiagaraContentSlot* BindNiagaraSystemContentSlot(UNiagaraComponent* Target, FName SlotId,
	                                                            const FOnModNiagaraSlotChanged& OnChanged,
	                                                            const FOnModSlotUpdated& OnChangedSimple);

	/** @brief The Cascade particle template.
	 * @param Target Live target in the game World.
	 * @param SlotId Public content key.
	 * @param OnChanged Optional callback with the returned slot.
	 * @param OnChangedSimple Alternative callback without arguments.
	 * @return Slot or null for invalid inputs or conflicting callbacks.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Content Slots",
	          meta = (DisplayName = "Bind Particle System Content Slot", ReturnDisplayName = "Slot",
	                  AutoCreateRefTerm = "OnChanged,OnChangedSimple", AdvancedDisplay = "OnChangedSimple"))
	static UModParticleSystemContentSlot*
	BindParticleSystemContentSlot(UParticleSystemComponent* Target, FName SlotId,
	                              const FOnModParticleSystemSlotChanged& OnChanged,
	                              const FOnModSlotUpdated& OnChangedSimple);

	/** @brief The texture of an image without resizing its brush.
	 * @param Target Live target in the game World.
	 * @param SlotId Public content key.
	 * @param OnChanged Optional callback with the returned slot.
	 * @param OnChangedSimple Alternative callback without arguments.
	 * @return Slot or null for invalid inputs or conflicting callbacks.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Content Slots",
	          meta = (DisplayName = "Bind Brush Texture Content Slot", ReturnDisplayName = "Slot",
	                  AutoCreateRefTerm = "OnChanged,OnChangedSimple", AdvancedDisplay = "OnChangedSimple"))
	static UModTexture2DContentSlot* BindBrushTextureContentSlot(UImage* Target, FName SlotId,
	                                                             const FOnModTexture2DSlotChanged& OnChanged,
	                                                             const FOnModSlotUpdated& OnChangedSimple);

	/** @brief The material of an image without replacing its brush style.
	 * @param Target Live target in the game World.
	 * @param SlotId Public content key.
	 * @param OnChanged Optional callback with the returned slot.
	 * @param OnChangedSimple Alternative callback without arguments.
	 * @return Slot or null for invalid inputs or conflicting callbacks.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Content Slots",
	          meta = (DisplayName = "Bind Brush Material Content Slot", ReturnDisplayName = "Slot",
	                  AutoCreateRefTerm = "OnChanged,OnChangedSimple", AdvancedDisplay = "OnChangedSimple"))
	static UModMaterialContentSlot* BindBrushMaterialContentSlot(UImage* Target, FName SlotId,
	                                                             const FOnModMaterialSlotChanged& OnChanged,
	                                                             const FOnModSlotUpdated& OnChangedSimple);

	/** @brief Binds a writable asset member on the calling Blueprint.
	 * @param Owner Calling object, supplied by the Blueprint.
	 * @param Variable Writable object member on the owning Blueprint.
	 * @param SlotId Public content key.
	 * @param OnChanged Optional callback with the returned slot.
	 * @param OnChangedSimple Alternative callback without arguments.
	 * @return Slot or null for invalid inputs or conflicting callbacks.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Content Slots",
	          meta = (DisplayName = "Bind Content Variable", ReturnDisplayName = "Slot", DefaultToSelf = "Owner",
	                  HidePin = "Owner", AutoCreateRefTerm = "OnChanged,OnChangedSimple",
	                  AdvancedDisplay = "OnChangedSimple"))
	static UModObjectContentSlot* BindContentVariable(UObject* Owner, FName Variable, FName SlotId,
	                                                  const FOnModObjectSlotChanged& OnChanged,
	                                                  const FOnModSlotUpdated& OnChangedSimple);

public:
	/** @brief Shares the runtime property filter with the editor picker.
	 * @param Field Candidate reflected property.
	 * @return True for writable, Blueprint-visible object references.
	 */
	static MODCONVENIENCE_API bool CanBindVariable(const FProperty& Field);
};
