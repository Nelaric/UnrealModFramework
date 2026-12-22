// Copyright (c) 2026 Nelaric Contributors
/** @file ModContentSlot.h
 * @brief Resolve a typed asset immediately or keep a field bound to its World.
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

/// Derives a stable key from an asset's package name, omitting the /Game/ root.
MODCONVENIENCE_API FName AssetId(const UObject* Asset);

/// Selects an authorized, type-compatible asset, or the supplied default.
MODCONVENIENCE_API FSelection Select(const UObject* Context, FName Id, UClass* Type, UObject* Default,
                                     bool bDescribe = false);
} // namespace Mod::Convenience

namespace Mod
{
/** @brief A reusable, typed query. Construction never opens or prepares the World.
 * @details Get follows the current selection. The fallback stays alive with this
 * handle. Keep a UE reference to any result retained outside the World.
 */
template <class T> class TContentSlot
{
public:
	/// Constructs an empty query.
	TContentSlot() = default;
	/// Stores the explicit key and a strong reference to the default.
	TContentSlot(const UObject* Context, FName Id, T* Default) : Source(Context), Key(Id), Original(Default)
	{
	}
	/// Derives the key from the default's package.
	TContentSlot(const UObject* Context, T* Default) : TContentSlot(Context, Convenience::AssetId(Default), Default)
	{
	}

	/// Resolves now. Before readiness or after teardown, returns the original.
	T* Get() const
	{
		return Cast<T>(Query().Asset);
	}
	/// Returns the original even while overridden.
	T* GetDefault() const
	{
		return Original.Get();
	}
	/// True when a Mod supplies the current result.
	bool IsOverridden() const
	{
		return !GetModId().IsEmpty();
	}
	/// Returns the selected Mod ID, or an empty string.
	FString GetModId() const
	{
		return Query().ModId;
	}
	/// Copies candidate descriptions in selection order.
	TArray<FString> GetCandidates() const
	{
		return Query(true).Candidates;
	}

private:
	/// Resolves only against the source object's current World.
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

/// One-shot selection. Accepts a T* or TObjectPtr<T>, returns a T*.
template <class Pointer>
auto ContentSlot(const UObject* Context, FName Id, Pointer Default) -> Convenience::TAssetClass<Pointer>*
{
	using T = Convenience::TAssetClass<Pointer>;
	return Cast<T>(Convenience::Select(Context, Id, T::StaticClass(), Default).Asset);
}

/// Uses the original asset's package path as the logical ID.
template <class Pointer> auto ContentSlot(const UObject* Context, Pointer Default) -> Convenience::TAssetClass<Pointer>*
{
	return ContentSlot(Context, Convenience::AssetId(Default), Default);
}

/** @brief Binds a mesh, texture or other asset field for the life of its owner.
 * @return False if the owner has no live World or the key is empty.
 * @details Applies immediately when ready. A later game assignment takes
 * precedence over restoration during unbind.
 */
template <class Owner, class Declaring, class Pointer>
bool BindContentSlot(Owner* Object, Pointer Declaring::* Field, FName Id)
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
