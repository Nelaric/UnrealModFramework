// Copyright (c) 2026 Nelaric Contributors
/** @file ModContentSlotObjects.h
 * @brief Blueprint views of game-thread content slot bindings.
 */
#pragma once

#include "CoreMinimal.h"
#include "ModContentSlot.h"
#include "ModContentSlotObjects.generated.h"

class UAnimationAsset;
class UMaterialInterface;
class UNiagaraSystem;
class UParticleSystem;
class USkeletalMesh;
class USoundBase;
class UStaticMesh;
class UTexture;
class UTexture2D;

/// Store this object to apply an asset later or remove the binding.
UCLASS(Abstract, MinimalAPI, BlueprintType, Transient)
class UModContentSlot : public UObject
{
	GENERATED_BODY()

public:
	/** @brief Finds the current provider.
	 * @return The Mod identifier, or empty for game content.
	 */
	UFUNCTION(BlueprintPure, Category = "Mod|Content Slots", meta = (DisplayName = "Get Mod ID"))
	FString GetModId() const
	{
		return Handle.GetModId();
	}

	/** @brief Lists candidates from the last resolution.
	 * @return Descriptions in precedence order.
	 */
	UFUNCTION(BlueprintPure, Category = "Mod|Content Slots", meta = (DisplayName = "Get Candidates"))
	TArray<FString> GetCandidates() const
	{
		return Handle.GetCandidates();
	}

	/** @brief Checks the registration and target.
	 * @return True while this handle is usable.
	 */
	UFUNCTION(BlueprintPure, Category = "Mod|Content Slots", meta = (DisplayName = "Is Bound"))
	bool IsBound() const
	{
		return Handle.IsBound();
	}

	/** @brief Checks the World selection.
	 * @return True after resolution in an active World.
	 */
	UFUNCTION(BlueprintPure, Category = "Mod|Content Slots", meta = (DisplayName = "Is Ready"))
	bool IsReady() const
	{
		return Handle.IsReady();
	}

	/** @brief Checks the source of the selected asset.
	 * @return True if a Mod won the selection.
	 */
	UFUNCTION(BlueprintPure, Category = "Mod|Content Slots", meta = (DisplayName = "Is Overridden"))
	bool IsOverridden() const
	{
		return Handle.IsOverridden();
	}

	/** @brief Compares the target to the resolved resource.
	 * @return True when both have the same value.
	 */
	UFUNCTION(BlueprintPure, Category = "Mod|Content Slots", meta = (DisplayName = "Is Applied"))
	bool IsApplied() const
	{
		return Handle.IsApplied();
	}

	/** @brief Writes the latest selection without notifying listeners.
	 * @return True if the target accepted the write.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Content Slots", meta = (DisplayName = "Apply"))
	bool Apply()
	{
		return Handle.Apply();
	}

	/** @brief Restores the original and keeps following this slot.
	 * @return True if the target accepted the write.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Content Slots", meta = (DisplayName = "Apply Default"))
	bool ApplyDefault()
	{
		return Handle.ApplyDefault();
	}

	/** @brief Cancels updates without changing the target.
	 * @return True on the first removal of a live binding.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Content Slots", meta = (DisplayName = "Remove Bind"))
	bool RemoveBind()
	{
		return Handle.RemoveBind();
	}

public:
	/** @brief Associates this object with its native registration.
	 * @param InHandle Binding created by the Blueprint function library.
	 */
	void Initialize(Mod::Convenience::FSlotHandle InHandle)
	{
		Handle = MoveTemp(InHandle);
	}

protected:
	/// Retaining a Blueprint handle never keeps a closed World alive.
	Mod::Convenience::FSlotHandle Handle;
};

/// Typed Blueprint access to USkeletalMesh selections.
UCLASS(MinimalAPI, BlueprintType, Transient)
class UModSkeletalMeshContentSlot final : public UModContentSlot
{
	GENERATED_BODY()

public:
	/** @brief Reads the current choice.
	 * @return The USkeletalMesh value, or null if unavailable.
	 */
	UFUNCTION(BlueprintPure, Category = "Mod|Content Slots", meta = (DisplayName = "Get"))
	USkeletalMesh* Get() const;

	/** @brief Reads the captured original.
	 * @return The USkeletalMesh value, or null if unavailable.
	 */
	UFUNCTION(BlueprintPure, Category = "Mod|Content Slots", meta = (DisplayName = "Get Default"))
	USkeletalMesh* GetDefault() const;

	/** @brief Reads the actual target value.
	 * @return The USkeletalMesh value, or null if unavailable.
	 */
	UFUNCTION(BlueprintPure, Category = "Mod|Content Slots", meta = (DisplayName = "Get Applied"))
	USkeletalMesh* GetApplied() const;
};

/// Typed Blueprint access to UStaticMesh selections.
UCLASS(MinimalAPI, BlueprintType, Transient)
class UModStaticMeshContentSlot final : public UModContentSlot
{
	GENERATED_BODY()

public:
	/** @brief Reads the current choice.
	 * @return The UStaticMesh value, or null if unavailable.
	 */
	UFUNCTION(BlueprintPure, Category = "Mod|Content Slots", meta = (DisplayName = "Get"))
	UStaticMesh* Get() const;

	/** @brief Reads the captured original.
	 * @return The UStaticMesh value, or null if unavailable.
	 */
	UFUNCTION(BlueprintPure, Category = "Mod|Content Slots", meta = (DisplayName = "Get Default"))
	UStaticMesh* GetDefault() const;

	/** @brief Reads the actual target value.
	 * @return The UStaticMesh value, or null if unavailable.
	 */
	UFUNCTION(BlueprintPure, Category = "Mod|Content Slots", meta = (DisplayName = "Get Applied"))
	UStaticMesh* GetApplied() const;
};

/// Typed Blueprint access to UAnimationAsset selections.
UCLASS(MinimalAPI, BlueprintType, Transient)
class UModAnimationContentSlot final : public UModContentSlot
{
	GENERATED_BODY()

public:
	/** @brief Reads the current choice.
	 * @return The UAnimationAsset value, or null if unavailable.
	 */
	UFUNCTION(BlueprintPure, Category = "Mod|Content Slots", meta = (DisplayName = "Get"))
	UAnimationAsset* Get() const;

	/** @brief Reads the captured original.
	 * @return The UAnimationAsset value, or null if unavailable.
	 */
	UFUNCTION(BlueprintPure, Category = "Mod|Content Slots", meta = (DisplayName = "Get Default"))
	UAnimationAsset* GetDefault() const;

	/** @brief Reads the actual target value.
	 * @return The UAnimationAsset value, or null if unavailable.
	 */
	UFUNCTION(BlueprintPure, Category = "Mod|Content Slots", meta = (DisplayName = "Get Applied"))
	UAnimationAsset* GetApplied() const;
};

/// Typed Blueprint access to UMaterialInterface selections.
UCLASS(MinimalAPI, BlueprintType, Transient)
class UModMaterialContentSlot final : public UModContentSlot
{
	GENERATED_BODY()

public:
	/** @brief Reads the current choice.
	 * @return The UMaterialInterface value, or null if unavailable.
	 */
	UFUNCTION(BlueprintPure, Category = "Mod|Content Slots", meta = (DisplayName = "Get"))
	UMaterialInterface* Get() const;

	/** @brief Reads the captured original.
	 * @return The UMaterialInterface value, or null if unavailable.
	 */
	UFUNCTION(BlueprintPure, Category = "Mod|Content Slots", meta = (DisplayName = "Get Default"))
	UMaterialInterface* GetDefault() const;

	/** @brief Reads the actual target value.
	 * @return The UMaterialInterface value, or null if unavailable.
	 */
	UFUNCTION(BlueprintPure, Category = "Mod|Content Slots", meta = (DisplayName = "Get Applied"))
	UMaterialInterface* GetApplied() const;
};

/// Typed Blueprint access to UTexture selections.
UCLASS(MinimalAPI, BlueprintType, Transient)
class UModTextureContentSlot final : public UModContentSlot
{
	GENERATED_BODY()

public:
	/** @brief Reads the current choice.
	 * @return The UTexture value, or null if unavailable.
	 */
	UFUNCTION(BlueprintPure, Category = "Mod|Content Slots", meta = (DisplayName = "Get"))
	UTexture* Get() const;

	/** @brief Reads the captured original.
	 * @return The UTexture value, or null if unavailable.
	 */
	UFUNCTION(BlueprintPure, Category = "Mod|Content Slots", meta = (DisplayName = "Get Default"))
	UTexture* GetDefault() const;

	/** @brief Reads the actual target value.
	 * @return The UTexture value, or null if unavailable.
	 */
	UFUNCTION(BlueprintPure, Category = "Mod|Content Slots", meta = (DisplayName = "Get Applied"))
	UTexture* GetApplied() const;
};

/// Typed Blueprint access to UTexture2D selections.
UCLASS(MinimalAPI, BlueprintType, Transient)
class UModTexture2DContentSlot final : public UModContentSlot
{
	GENERATED_BODY()

public:
	/** @brief Reads the current choice.
	 * @return The UTexture2D value, or null if unavailable.
	 */
	UFUNCTION(BlueprintPure, Category = "Mod|Content Slots", meta = (DisplayName = "Get"))
	UTexture2D* Get() const;

	/** @brief Reads the captured original.
	 * @return The UTexture2D value, or null if unavailable.
	 */
	UFUNCTION(BlueprintPure, Category = "Mod|Content Slots", meta = (DisplayName = "Get Default"))
	UTexture2D* GetDefault() const;

	/** @brief Reads the actual target value.
	 * @return The UTexture2D value, or null if unavailable.
	 */
	UFUNCTION(BlueprintPure, Category = "Mod|Content Slots", meta = (DisplayName = "Get Applied"))
	UTexture2D* GetApplied() const;
};

/// Typed Blueprint access to USoundBase selections.
UCLASS(MinimalAPI, BlueprintType, Transient)
class UModSoundContentSlot final : public UModContentSlot
{
	GENERATED_BODY()

public:
	/** @brief Reads the current choice.
	 * @return The USoundBase value, or null if unavailable.
	 */
	UFUNCTION(BlueprintPure, Category = "Mod|Content Slots", meta = (DisplayName = "Get"))
	USoundBase* Get() const;

	/** @brief Reads the captured original.
	 * @return The USoundBase value, or null if unavailable.
	 */
	UFUNCTION(BlueprintPure, Category = "Mod|Content Slots", meta = (DisplayName = "Get Default"))
	USoundBase* GetDefault() const;

	/** @brief Reads the actual target value.
	 * @return The USoundBase value, or null if unavailable.
	 */
	UFUNCTION(BlueprintPure, Category = "Mod|Content Slots", meta = (DisplayName = "Get Applied"))
	USoundBase* GetApplied() const;
};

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

/// Typed Blueprint access to UParticleSystem selections.
UCLASS(MinimalAPI, BlueprintType, Transient)
class UModParticleSystemContentSlot final : public UModContentSlot
{
	GENERATED_BODY()

public:
	/** @brief Reads the current choice.
	 * @return The UParticleSystem value, or null if unavailable.
	 */
	UFUNCTION(BlueprintPure, Category = "Mod|Content Slots", meta = (DisplayName = "Get"))
	UParticleSystem* Get() const;

	/** @brief Reads the captured original.
	 * @return The UParticleSystem value, or null if unavailable.
	 */
	UFUNCTION(BlueprintPure, Category = "Mod|Content Slots", meta = (DisplayName = "Get Default"))
	UParticleSystem* GetDefault() const;

	/** @brief Reads the actual target value.
	 * @return The UParticleSystem value, or null if unavailable.
	 */
	UFUNCTION(BlueprintPure, Category = "Mod|Content Slots", meta = (DisplayName = "Get Applied"))
	UParticleSystem* GetApplied() const;
};

/// Typed Blueprint access to UObject selections.
UCLASS(MinimalAPI, BlueprintType, Transient)
class UModObjectContentSlot final : public UModContentSlot
{
	GENERATED_BODY()

public:
	/** @brief Reads the current choice.
	 * @return The UObject value, or null if unavailable.
	 */
	UFUNCTION(BlueprintPure, Category = "Mod|Content Slots", meta = (DisplayName = "Get"))
	UObject* Get() const;

	/** @brief Reads the captured original.
	 * @return The UObject value, or null if unavailable.
	 */
	UFUNCTION(BlueprintPure, Category = "Mod|Content Slots", meta = (DisplayName = "Get Default"))
	UObject* GetDefault() const;

	/** @brief Reads the actual target value.
	 * @return The UObject value, or null if unavailable.
	 */
	UFUNCTION(BlueprintPure, Category = "Mod|Content Slots", meta = (DisplayName = "Get Applied"))
	UObject* GetApplied() const;
};
