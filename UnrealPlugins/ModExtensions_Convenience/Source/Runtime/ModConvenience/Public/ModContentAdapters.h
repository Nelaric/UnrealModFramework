// Copyright (c) 2026 Nelaric Contributors
/** @file ModContentAdapters.h
 * @brief Writable component and custom property targets for content slots.
 */
#pragma once

#include "ModContentSlot.h"

class UAnimationAsset;
class UAudioComponent;
class UDecalComponent;
class UImage;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UMeshComponent;
class UNiagaraComponent;
class UNiagaraSystem;
class UObject;
class UParticleSystem;
class UParticleSystemComponent;
class USkeletalMesh;
class USkeletalMeshComponent;
class USoundBase;
class UStaticMesh;
class UStaticMeshComponent;
class UTexture;
class UTexture2D;

/// Typed targets for the game-thread BindContentSlot API.
namespace Mod
{
/** @brief Adapts a UObject getter and setter or equivalent callables.
 * @tparam Owner UObject type used as the receiver.
 * @tparam Getter Callable reading a raw pointer or TObjectPtr.
 * @tparam Setter Callable accepting the receiver and a raw asset pointer.
 * @param Object Weakly tracked property owner.
 * @param Read Member function or callable invoked with Object.
 * @param Write Setter returning void or a success flag.
 * @return A target identified by the receiver and getter.
 * @pre Use a distinct getter for each property on the same object.
 */
template <class Owner, class Getter, class Setter> auto Property(Owner* Object, Getter Read, Setter Write)
{
	using T = Convenience::TAssetClass<std::remove_cvref_t<std::invoke_result_t<Getter&, Owner*>>>;
	TContentTarget<T> Target;
	if (!IsInGameThread() || !IsValid(Object))
	{
		return Target;
	}
	if constexpr (std::is_pointer_v<Getter> || std::is_member_pointer_v<Getter>)
	{
		if (Read == nullptr)
		{
			return Target;
		}
	}
	if constexpr (std::is_pointer_v<Setter> || std::is_member_pointer_v<Setter>)
	{
		if (Write == nullptr)
		{
			return Target;
		}
	}
	auto& Access = Target.Access;
	Access.Owner = Object;
	Access.Property = Convenience::TypeKey<Getter>();
	if constexpr (std::is_pointer_v<Getter> || std::is_member_pointer_v<Getter>)
	{
		// Member functions with identical signatures still name distinct fields.
		static TArray<Getter> Getters;
		Access.Index = Getters.AddUnique(Read);
	}
	Access.Read = [Object, Read = MoveTemp(Read)]() mutable -> UObject* { return std::invoke(Read, Object); };
	Access.Write = [Object, Write = MoveTemp(Write)](UObject* Asset) mutable
	{
		T* Value = Cast<T>(Asset);
		if constexpr (std::is_void_v<std::invoke_result_t<Setter&, Owner*, T*>>)
		{
			std::invoke(Write, Object, Value);
			return true;
		}
		else
		{
			return static_cast<bool>(std::invoke(Write, Object, Value));
		}
	};
	return Target;
}

/** @brief The skeletal mesh rendered by a character or other mesh component.
 * @param Target Live object to bind on the game thread.
 * @return A target for BindContentSlot.
 */
MODCONVENIENCE_API TContentTarget<USkeletalMesh> SkeletalMesh(USkeletalMeshComponent* Target);

/** @brief The static mesh on a movable component.
 * @param Target Live object to bind on the game thread.
 * @return A target for BindContentSlot.
 */
MODCONVENIENCE_API TContentTarget<UStaticMesh> StaticMesh(UStaticMeshComponent* Target);

/** @brief The current animation of a single-node player.
 * @param Target Live object to bind on the game thread.
 * @return A target for BindContentSlot.
 */
MODCONVENIENCE_API TContentTarget<UAnimationAsset> Animation(USkeletalMeshComponent* Target);

/** @brief A material selected by element index.
 * @param Target Live object to bind on the game thread.
 * @param ElementIndex Zero-based material element.
 * @return A target for BindContentSlot.
 */
MODCONVENIENCE_API TContentTarget<UMaterialInterface> Material(UMeshComponent* Target, int32 ElementIndex);

/** @brief A material located by slot name even after a mesh change.
 * @param Target Live object to bind on the game thread.
 * @param MaterialSlot Name of the material slot on the mesh.
 * @return A target for BindContentSlot.
 */
MODCONVENIENCE_API TContentTarget<UMaterialInterface> MaterialByName(UMeshComponent* Target, FName MaterialSlot);

/** @brief The surface material of a decal.
 * @param Target Live object to bind on the game thread.
 * @return A target for BindContentSlot.
 */
MODCONVENIENCE_API TContentTarget<UMaterialInterface> DecalMaterial(UDecalComponent* Target);

/** @brief A named texture on an existing dynamic material.
 * @param Target Live object to bind on the game thread.
 * @param ParameterName Texture parameter declared by the material.
 * @return A target for BindContentSlot.
 */
MODCONVENIENCE_API TContentTarget<UTexture> TextureParameter(UMaterialInstanceDynamic* Target, FName ParameterName);

/** @brief The sound assigned to an audio component.
 * @param Target Live object to bind on the game thread.
 * @return A target for BindContentSlot.
 */
MODCONVENIENCE_API TContentTarget<USoundBase> Sound(UAudioComponent* Target);

#if MODCONVENIENCE_WITH_NIAGARA
/** @brief The Niagara system, preserving compatible user parameters.
 * @param Target Live object to bind on the game thread.
 * @return A target for BindContentSlot.
 */
MODCONVENIENCE_API TContentTarget<UNiagaraSystem> NiagaraSystem(UNiagaraComponent* Target);
#endif

/** @brief The Cascade particle template.
 * @param Target Live object to bind on the game thread.
 * @return A target for BindContentSlot.
 */
MODCONVENIENCE_API TContentTarget<UParticleSystem> ParticleSystem(UParticleSystemComponent* Target);

/** @brief The texture of an image without resizing its brush.
 * @param Target Live object to bind on the game thread.
 * @return A target for BindContentSlot.
 */
MODCONVENIENCE_API TContentTarget<UTexture2D> BrushTexture(UImage* Target);

/** @brief The material of an image without replacing its brush style.
 * @param Target Live object to bind on the game thread.
 * @return A target for BindContentSlot.
 */
MODCONVENIENCE_API TContentTarget<UMaterialInterface> BrushMaterial(UImage* Target);
} // namespace Mod
