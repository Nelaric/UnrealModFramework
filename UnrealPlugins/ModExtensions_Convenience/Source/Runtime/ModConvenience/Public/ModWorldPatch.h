// Copyright (c) 2026 Nelaric Contributors
/** @file ModWorldPatch.h
 * @brief Dynamic, instance-scoped scene anchors and typed data contributions.
 */
#pragma once

#include "ModConvenienceTypes.h"

class USceneComponent;

namespace Mod
{
/// Installs an authority-side spawn point. An empty ID uses the component's name.
MODCONVENIENCE_API bool SpawnAnchor(USceneComponent* Point, FName Id = NAME_None);
/// Attachment and spawn capabilities are separate, even on the same component.
MODCONVENIENCE_API bool AttachAnchor(USceneComponent* Point, FName Id = NAME_None, FName Socket = NAME_None);
/// Removes all matching effects on this specific component. Empty ID removes all of its anchors.
MODCONVENIENCE_API void RemoveAnchor(USceneComponent* Point, FName Id = NAME_None);

namespace Convenience
{
/// A temporary list of selected data assets keyed by their leaf package names.
MODCONVENIENCE_API TArray<TPair<FName, UObject*>> DataEntries(const UObject* Context, FName Id, UClass* Type);

/// Container policies track exactly which entries the binding owns.
template <class Container> struct TMerge;

/// Appends only distinct assets.
template <class Pointer> struct TMerge<TArray<Pointer>>
{
	/// Data asset class.
	using T = TAssetClass<Pointer>;
	/// Array supplied by the caller.
	using Container = TArray<Pointer>;

	/// Returns true only when this asset was appended.
	static bool Add(Container& Items, FName, T* Asset)
	{
		if (Items.Contains(Asset))
		{
			return false;
		}
		Items.Add(Asset);
		return true;
	}

	/// Removes at most one copy.
	static void Undo(Container& Items, FName, T* Asset)
	{
		Items.RemoveSingle(Asset);
	}
};

/// Adds only unoccupied keys.
template <class Pointer> struct TMerge<TMap<FName, Pointer>>
{
	/// Data asset class.
	using T = TAssetClass<Pointer>;
	/// Map supplied by the caller.
	using Container = TMap<FName, Pointer>;

	/// Preserves both game entries and earlier winning contributions.
	static bool Add(Container& Items, FName Id, T* Asset)
	{
		if (Items.Contains(Id))
		{
			return false;
		}
		Items.Add(Id, Asset);
		return true;
	}

	/// Keeps subsequent gameplay edits to the same key.
	static void Undo(Container& Items, FName Id, T* Asset)
	{
		if (const Pointer* Value = Items.Find(Id); Value && *Value == Asset)
		{
			Items.Remove(Id);
		}
	}
};
} // namespace Convenience

/// Merges once and returns the number of additions. Existing entries win.
template <class Container> int32 ExtendData(const UObject* Context, FName Id, Container& Items)
{
	using Merge = Convenience::TMerge<Container>;
	using T = typename Merge::T;
	int32 Count = 0;
	for (const auto& Entry : Convenience::DataEntries(Context, Id, T::StaticClass()))
	{
		if (Merge::Add(Items, Entry.Key, CastChecked<T>(Entry.Value)))
		{
			++Count;
		}
	}
	return Count;
}

/// Keeps an array or name-keyed map in sync. Removal undoes only entries this binding actually inserted.
template <class Owner, class Declaring, class Container>
bool BindData(Owner* Object, Container Declaring::* Field, FName Id)
{
	using Merge = Convenience::TMerge<Container>;
	using T = typename Merge::T;
	if (!IsInGameThread() || !IsValid(Object) || !Field)
	{
		return false;
	}
	return Convenience::BindMember(Object, &(Object->*Field), Id,
	                               [Field, Id](UObject& Live) -> Convenience::FMemberAction
	                               {
		                               const auto Entries = Convenience::DataEntries(&Live, Id, T::StaticClass());
		                               if (!IsValid(&Live))
		                               {
			                               return {};
		                               }
		                               auto& Items = static_cast<Owner&>(Live).*Field;
		                               TArray<TPair<FName, TWeakObjectPtr<T>>> Added;
		                               for (const auto& Entry : Entries)
		                               {
			                               auto* Asset = CastChecked<T>(Entry.Value);
			                               if (Merge::Add(Items, Entry.Key, Asset))
			                               {
				                               Added.Emplace(Entry.Key, Asset);
			                               }
		                               }
		                               return [Field, Added = MoveTemp(Added)](UObject& Target)
		                               {
			                               auto& Current = static_cast<Owner&>(Target).*Field;
			                               for (const auto& Entry : Added)
			                               {
				                               if (T* Asset = Entry.Value.Get())
				                               {
					                               Merge::Undo(Current, Entry.Key, Asset);
				                               }
			                               }
		                               };
	                               });
}
} // namespace Mod
