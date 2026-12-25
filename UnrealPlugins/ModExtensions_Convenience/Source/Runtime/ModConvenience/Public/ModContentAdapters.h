// Copyright (c) 2026 Nelaric Contributors
/** @file ModContentAdapters.h
 * @brief Writable component and custom property targets for content slots.
 */
#pragma once

#include "ModContentSlot.h"
#include <utility>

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

/** @brief Supplies typed accessors for a receiver and an asset class.
 * @tparam Target Native receiver class without the pointer wrapper.
 * @tparam Asset Resource selected by the binding.
 */
template <class Target, class Asset> struct TContentAdapter
{
};

/** @brief Borrows a writable asset variable until RemoveBind.
 * @tparam T Asset class stored in the variable.
 */
template <class T> struct TContentAdapter<T, T>
{
	/** @brief Adapts a stable raw pointer.
	 * @param Value Addressable pointer, including a null initial value.
	 * @return Accessors for direct assignment.
	 */
	static TContentTarget<T> Make(T*& Value)
	{
		return Convenience::VariableTarget<T>(Value);
	}

	/** @brief Adapts a stable reflected pointer.
	 * @param Value Addressable pointer, including a null initial value.
	 * @return Accessors for direct assignment.
	 */
	static TContentTarget<T> Make(TObjectPtr<T>& Value)
	{
		return Convenience::VariableTarget<T>(Value);
	}
};

/// Adapts USkeletalMeshComponent to USkeletalMesh.
template <> struct TContentAdapter<USkeletalMeshComponent, USkeletalMesh>
{
	/** @brief The skeletal mesh rendered by a character or other mesh component.
	 * @param Target Live object to bind on the game thread.
	 * @return Accessors for the selected property.
	 */
	static MODCONVENIENCE_API TContentTarget<USkeletalMesh> Make(USkeletalMeshComponent* Target);
};

/// Adapts UStaticMeshComponent to UStaticMesh.
template <> struct TContentAdapter<UStaticMeshComponent, UStaticMesh>
{
	/** @brief The static mesh on a movable component.
	 * @param Target Live object to bind on the game thread.
	 * @return Accessors for the selected property.
	 */
	static MODCONVENIENCE_API TContentTarget<UStaticMesh> Make(UStaticMeshComponent* Target);
};

/// Adapts USkeletalMeshComponent to UAnimationAsset.
template <> struct TContentAdapter<USkeletalMeshComponent, UAnimationAsset>
{
	/** @brief The current animation of a single-node player.
	 * @param Target Live object to bind on the game thread.
	 * @return Accessors for the selected property.
	 */
	static MODCONVENIENCE_API TContentTarget<UAnimationAsset> Make(USkeletalMeshComponent* Target);
};

/// Adapts UMeshComponent to UMaterialInterface.
template <> struct TContentAdapter<UMeshComponent, UMaterialInterface>
{
	/** @brief A material selected by element index.
	 * @param Target Live object to bind on the game thread.
	 * @param ElementIndex Zero-based material element.
	 * @return Accessors for the selected property.
	 */
	static MODCONVENIENCE_API TContentTarget<UMaterialInterface> Make(UMeshComponent* Target, int32 ElementIndex);

	/** @brief A material located by slot name even after a mesh change.
	 * @param Target Live object to bind on the game thread.
	 * @param MaterialSlot Name of the material slot on the mesh.
	 * @return Accessors for the selected property.
	 */
	static MODCONVENIENCE_API TContentTarget<UMaterialInterface> Make(UMeshComponent* Target, FName MaterialSlot);
};

/// Adapts UDecalComponent to UMaterialInterface.
template <> struct TContentAdapter<UDecalComponent, UMaterialInterface>
{
	/** @brief The surface material of a decal.
	 * @param Target Live object to bind on the game thread.
	 * @return Accessors for the selected property.
	 */
	static MODCONVENIENCE_API TContentTarget<UMaterialInterface> Make(UDecalComponent* Target);
};

/// Adapts UMaterialInstanceDynamic to UTexture.
template <> struct TContentAdapter<UMaterialInstanceDynamic, UTexture>
{
	/** @brief A named texture on an existing dynamic material.
	 * @param Target Live object to bind on the game thread.
	 * @param ParameterName Texture parameter declared by the material.
	 * @return Accessors for the selected property.
	 */
	static MODCONVENIENCE_API TContentTarget<UTexture> Make(UMaterialInstanceDynamic* Target, FName ParameterName);
};

/// Adapts UAudioComponent to USoundBase.
template <> struct TContentAdapter<UAudioComponent, USoundBase>
{
	/** @brief The sound assigned to an audio component.
	 * @param Target Live object to bind on the game thread.
	 * @return Accessors for the selected property.
	 */
	static MODCONVENIENCE_API TContentTarget<USoundBase> Make(UAudioComponent* Target);
};

#if MODCONVENIENCE_WITH_NIAGARA
/// Adapts UNiagaraComponent to UNiagaraSystem.
template <> struct TContentAdapter<UNiagaraComponent, UNiagaraSystem>
{
	/** @brief The Niagara system, preserving compatible user parameters.
	 * @param Target Live object to bind on the game thread.
	 * @return Accessors for the selected property.
	 */
	static MODCONVENIENCE_API TContentTarget<UNiagaraSystem> Make(UNiagaraComponent* Target);
};
#endif

/// Adapts UParticleSystemComponent to UParticleSystem.
template <> struct TContentAdapter<UParticleSystemComponent, UParticleSystem>
{
	/** @brief The Cascade particle template.
	 * @param Target Live object to bind on the game thread.
	 * @return Accessors for the selected property.
	 */
	static MODCONVENIENCE_API TContentTarget<UParticleSystem> Make(UParticleSystemComponent* Target);
};

/// Adapts UImage to UTexture2D.
template <> struct TContentAdapter<UImage, UTexture2D>
{
	/** @brief The texture of an image without resizing its brush.
	 * @param Target Live object to bind on the game thread.
	 * @return Accessors for the selected property.
	 */
	static MODCONVENIENCE_API TContentTarget<UTexture2D> Make(UImage* Target);
};

/// Adapts UImage to UMaterialInterface.
template <> struct TContentAdapter<UImage, UMaterialInterface>
{
	/** @brief The material of an image without replacing its brush style.
	 * @param Target Live object to bind on the game thread.
	 * @return Accessors for the selected property.
	 */
	static MODCONVENIENCE_API TContentTarget<UMaterialInterface> Make(UImage* Target);
};

namespace Convenience
{
/** @brief Uses the receiver default only when the caller omitted the type.
 * @tparam T Base receiver selected for this operation.
 * @tparam Asset Explicit resource or void.
 * @tparam Default Usual resource for this receiver.
 */
template <class T, class Asset, class Default>
using TAdapterFor = TContentAdapter<T, std::conditional_t<std::is_void_v<Asset>, Default, Asset>>;

/** @brief Resolves derived components before falling back to a variable.
 * @tparam T Pointee of the native or reflected pointer.
 * @tparam Asset Explicit resource or void.
 * @tparam WithSelector Whether a material slot or parameter was supplied.
 * @return Stateless adapter for the requested operation.
 */
template <class T, class Asset, bool WithSelector> consteval auto SelectAdapter()
{
	if constexpr (WithSelector && std::is_convertible_v<T*, UMeshComponent*>)
	{
		return TAdapterFor<UMeshComponent, Asset, UMaterialInterface>{};
	}
	else if constexpr (std::is_convertible_v<T*, USkeletalMeshComponent*>)
	{
		return TAdapterFor<USkeletalMeshComponent, Asset, USkeletalMesh>{};
	}
	else if constexpr (std::is_convertible_v<T*, UStaticMeshComponent*>)
	{
		return TAdapterFor<UStaticMeshComponent, Asset, UStaticMesh>{};
	}
	else if constexpr (std::is_convertible_v<T*, UDecalComponent*>)
	{
		return TAdapterFor<UDecalComponent, Asset, UMaterialInterface>{};
	}
	else if constexpr (std::is_convertible_v<T*, UMaterialInstanceDynamic*>)
	{
		return TAdapterFor<UMaterialInstanceDynamic, Asset, UTexture>{};
	}
	else if constexpr (std::is_convertible_v<T*, UAudioComponent*>)
	{
		return TAdapterFor<UAudioComponent, Asset, USoundBase>{};
	}
#if MODCONVENIENCE_WITH_NIAGARA
	else if constexpr (std::is_convertible_v<T*, UNiagaraComponent*>)
	{
		return TAdapterFor<UNiagaraComponent, Asset, UNiagaraSystem>{};
	}
#endif
	else if constexpr (std::is_convertible_v<T*, UParticleSystemComponent*>)
	{
		return TAdapterFor<UParticleSystemComponent, Asset, UParticleSystem>{};
	}
	else if constexpr (std::is_convertible_v<T*, UImage*>)
	{
		return TAdapterFor<UImage, Asset, UTexture2D>{};
	}
	else if constexpr (std::is_convertible_v<T*, UMeshComponent*>)
	{
		return TAdapterFor<UMeshComponent, Asset, UMaterialInterface>{};
	}
	else
	{
		return TAdapterFor<T, Asset, T>{};
	}
}

/** @brief Maps a pointer expression to its specialization.
 * @tparam Asset Explicit resource or void.
 * @tparam Pointer Raw pointer or TObjectPtr expression.
 * @tparam WithSelector Whether an element or parameter is present.
 */
template <class Asset, class Pointer, bool WithSelector>
using TSlotAdapter = decltype(SelectAdapter<TAssetClass<std::remove_cvref_t<Pointer>>, Asset, WithSelector>());

/** @brief Checks the target, optional selector and exact callback together.
 * @tparam Adapter Selected receiver and resource specialization.
 * @tparam Pointer Target expression with its value category.
 * @tparam Callback Deferred handler or null.
 * @tparam Selector Optional element index or name.
 */
template <class Adapter, class Pointer, class Callback, class... Selector>
concept CSlotBinding = requires(Pointer&& Value, FName Id, Callback Fn, Selector... Args) {
	Mod::BindContentSlot(Adapter::Make(std::forward<Pointer>(Value), Args...), Id, MoveTemp(Fn));
};
} // namespace Convenience

/** @brief Binds a component, widget or stable asset variable in one call.
 * @tparam Asset Optional asset type overriding the target default.
 * @tparam Pointer Raw pointer or TObjectPtr, inferred from the target.
 * @tparam Callback Optional nullary or typed slot handler.
 * @param Target Receiver or writable variable with stable storage.
 * @param Id Public content key.
 * @param OnChanged Deferred update, or null for automatic writes.
 * @pre Call RemoveBind before destroying a variable or callback capture.
 * @return Shared typed handle, empty on registration failure.
 */
template <class Asset = void, class Pointer, class Callback = std::nullptr_t>
    requires Convenience::CSlotBinding<Convenience::TSlotAdapter<Asset, Pointer, false>, Pointer, Callback>
[[nodiscard]] auto BindContentSlot(Pointer&& Target, FName Id, Callback OnChanged = nullptr)
{
	using Adapter = Convenience::TSlotAdapter<Asset, Pointer, false>;
	return BindContentSlot(Adapter::Make(std::forward<Pointer>(Target)), Id, MoveTemp(OnChanged));
}

/** @brief Binds a mesh material or a dynamic material texture parameter.
 * @tparam Asset Optional asset type overriding the target default.
 * @tparam Pointer Raw pointer or TObjectPtr to the receiver.
 * @tparam Selector Element index, material slot name or parameter name.
 * @tparam Callback Optional nullary or typed slot handler.
 * @param Target Component or dynamic material.
 * @param Id Public content key.
 * @param Key Index or name locating the property on the target.
 * @param OnChanged Deferred update, or null for automatic writes.
 * @return Shared typed handle, empty on registration failure.
 */
template <class Asset = void, class Pointer, class Selector, class Callback = std::nullptr_t>
    requires(std::same_as<Selector, int32> || std::same_as<Selector, FName> || std::same_as<Selector, const TCHAR*>) &&
            Convenience::CSlotBinding<Convenience::TSlotAdapter<Asset, Pointer, true>, Pointer, Callback, Selector>
[[nodiscard]] auto BindContentSlot(Pointer&& Target, FName Id, Selector Key, Callback OnChanged = nullptr)
{
	using Adapter = Convenience::TSlotAdapter<Asset, Pointer, true>;
	return BindContentSlot(Adapter::Make(std::forward<Pointer>(Target), Key), Id, MoveTemp(OnChanged));
}
} // namespace Mod
