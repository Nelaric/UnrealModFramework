// Copyright (c) 2026 Nelaric Contributors
/** @file ModContentSlot.h
 * @brief Resolve a typed asset once or bind a field to its World.
 */
#pragma once

#include "ModConvenienceTypes.h"

namespace Mod::Convenience
{
/// A synchronous borrow from a World. Metadata is copied only when requested.
struct FSelection
{
	/// Borrowed for the current World.
	UObject* Asset = nullptr;
	/// Empty for game-owned assets.
	FString ModId;
	/// Populated only for diagnostic queries.
	TArray<FString> Candidates;
};

/** @brief Derives a stable key from an asset's package name, omitting the
 * /Game/ root.
 * @param Asset Game asset whose package supplies the key.
 * @return Package-derived key, or none for a null asset.
 */
MODCONVENIENCE_API FName AssetId(const UObject* Asset);

/** @brief Selects an authorized, type-compatible asset, or the supplied
 * default.
 * @param Context Live object identifying the calling World.
 * @param Id Logical identifier within the current World.
 * @param Type Expected asset class.
 * @param Default Original value used when no candidate is available.
 * @param bDescribe Include diagnostics for candidate selection.
 * @return Borrowed asset and its provenance, with optional diagnostics.
 */
MODCONVENIENCE_API FSelection Select(const UObject* Context, FName Id, UClass* Type, UObject* Default,
                                     bool bDescribe = false);
} // namespace Mod::Convenience

namespace Mod
{
/** @brief A reusable, typed query. Construction never opens or prepares the
 * World.
 * @details Get follows the current selection. The fallback stays alive
 * with this handle. Keep a UE reference to any result retained outside the
 * World.
 * @tparam T Asset class accepted by this query.
 */
template <class T> class TContentSlot
{
public:
	/// Constructs an empty query.
	TContentSlot() = default;
	/** @brief Stores the explicit key and a strong reference to the default.
	 * @param Context Live object identifying the calling World.
	 * @param Id Logical identifier within the current World.
	 * @param Default Original value used when no candidate is available.
	 */
	TContentSlot(const UObject* Context, FName Id, T* Default) : Source(Context), Key(Id), Original(Default)
	{
	}
	/** @brief Derives the key from the default's package.
	 * @param Context Live object identifying the calling World.
	 * @param Default Original value used when no candidate is available.
	 */
	TContentSlot(const UObject* Context, T* Default) : TContentSlot(Context, Convenience::AssetId(Default), Default)
	{
	}

	/** @brief Resolves now. Before readiness or after teardown, returns the
	 * original.
	 * @return Selected asset or the original when unavailable.
	 */
	T* Get() const
	{
		return Cast<T>(Query().Asset);
	}
	/** @brief Returns the original even while overridden.
	 * @return The fallback asset kept by the handle.
	 */
	T* GetDefault() const
	{
		return Original.Get();
	}
	/** @brief True when a Mod supplies the current result.
	 * @return True when the selected asset came from a Mod.
	 */
	bool IsOverridden() const
	{
		return !GetModId().IsEmpty();
	}
	/** @brief Returns the selected Mod ID, or an empty string.
	 * @return Selected Mod identifier or an empty string.
	 */
	FString GetModId() const
	{
		return Query().ModId;
	}
	/** @brief Copies candidate descriptions in selection order.
	 * @return Candidate descriptions ordered by precedence.
	 */
	TArray<FString> GetCandidates() const
	{
		return Query(true).Candidates;
	}

private:
	/** @brief Resolves only against the source object's current World.
	 * @param bDescribe Include diagnostics for candidate selection.
	 * @return Result for the current World, including the fallback.
	 */
	Convenience::FSelection Query(bool bDescribe = false) const
	{
		return Convenience::Select(Source.Get(), Key, T::StaticClass(), Original.Get(), bDescribe);
	}

	/// Context is never kept alive by this query.
	TWeakObjectPtr<const UObject> Source;
	/// Stable logical asset identifier.
	FName Key;
	/// Owned fallback for the lifetime of this handle.
	TStrongObjectPtr<T> Original;
};

/** @brief One-shot selection. Accepts a T* or TObjectPtr<T>, returns a T*.
 * @tparam Pointer Raw UObject pointer or TObjectPtr field type.
 * @param Context Live object identifying the calling World.
 * @param Id Logical identifier within the current World.
 * @param Default Original value used when no candidate is available.
 * @return Selected asset or the original when unavailable.
 */
template <class Pointer>
auto ContentSlot(const UObject* Context, FName Id, Pointer Default) -> Convenience::TAssetClass<Pointer>*
{
	using T = Convenience::TAssetClass<Pointer>;
	return Cast<T>(Convenience::Select(Context, Id, T::StaticClass(), Default).Asset);
}

/** @brief Uses the original asset's package path as the logical ID.
 * @tparam Pointer Raw UObject pointer or TObjectPtr field type.
 * @param Context Live object identifying the calling World.
 * @param Default Original value used when no candidate is available.
 * @return Selected asset or the original when unavailable.
 */
template <class Pointer> auto ContentSlot(const UObject* Context, Pointer Default) -> Convenience::TAssetClass<Pointer>*
{
	return ContentSlot(Context, Convenience::AssetId(Default), Default);
}

/** @brief Binds a mesh, texture or other asset field for the life of its
 * owner.
 * @details Applies immediately when ready. A later game assignment takes
 * precedence over restoration during unbind.
 * @tparam Owner UObject class owning the field or callback.
 * @tparam Declaring Class declaring the member.
 * @tparam Pointer Raw UObject pointer or TObjectPtr field type.
 * @param Object Live owner of the member.
 * @param Field Pointer to the member on the owning object.
 * @param Id Logical identifier within the current World.
 * @return False if the owner has no live World or the key is empty.
 */
template <class Owner, class Declaring, class Pointer>
bool BindContentSlot(Owner* Object, Pointer Declaring::*Field, FName Id)
{
	using T = Convenience::TAssetClass<Pointer>;
	if (!IsInGameThread() || !IsValid(Object) || !Field)
	{
		return false;
	}
	return Convenience::BindMember(Object, &(Object->*Field), Id,
	                               [Field, Id](UObject& Live) -> Convenience::FMemberAction
	                               {
		                               auto& Value = static_cast<Owner&>(Live).*Field;
		                               T* Original = Value;
		                               T* Asset = ContentSlot(&Live, Id, Original);
		                               if (Asset == Original || !IsValid(&Live))
		                               {
			                               return {};
		                               }
		                               Value = Asset;
		                               return [Field, Before = TStrongObjectPtr<T>(Original),
		                                       Applied = TWeakObjectPtr<T>(Asset)](UObject& Target)
		                               {
			                               auto& Current = static_cast<Owner&>(Target).*Field;
			                               if (Current == Applied.Get())
			                               {
				                               Current = Before.Get();
			                               }
		                               };
	                               });
}
} // namespace Mod
