// Copyright (c) 2026 Nelaric Contributors
/** @file ModWorldPatch.h
 * @brief Dynamic, instance-scoped scene anchors and typed data contributions.
 */
#pragma once

#include "ModConvenienceTypes.h"

class USceneComponent;

namespace Mod
{
/** @brief Installs an authority-side spawn point. An empty ID uses the
 * component's name.
 * @param Point Component whose transform locates the anchor.
 * @param Id Logical identifier within the current World.
 * @return True if the anchor was accepted or already installed.
 */
MODCONVENIENCE_API bool SpawnAnchor(USceneComponent* Point, FName Id = NAME_None);
/** @brief Attachment and spawn capabilities are separate, even on the same
 * component.
 * @param Point Component whose transform locates the anchor.
 * @param Id Logical identifier within the current World.
 * @param Socket Optional socket on the parent component.
 * @return True if the anchor was accepted or already installed.
 */
MODCONVENIENCE_API bool AttachAnchor(USceneComponent* Point, FName Id = NAME_None, FName Socket = NAME_None);
/** @brief Removes all matching effects on this specific component. Empty ID
 * removes all of its anchors.
 * @param Point Component whose transform locates the anchor.
 * @param Id Logical name, or none to remove all anchors at Point.
 */
MODCONVENIENCE_API void RemoveAnchor(USceneComponent* Point, FName Id = NAME_None);

namespace Convenience
{
/** @brief A temporary list of selected data assets keyed by their leaf
 * package names.
 * @param Context Live object identifying the calling World.
 * @param Id Logical identifier within the current World.
 * @param Type Expected asset class.
 * @return Type-compatible assets in profile order.
 */
MODCONVENIENCE_API TArray<TPair<FName, UObject*>> DataEntries(const UObject* Context, FName Id, UClass* Type);

/** @brief Container policies track exactly which entries the binding owns.
 * @tparam Container Array or name-keyed map of data asset references.
 */
template <class Container> struct TMerge;

/** @brief Appends only distinct assets.
 * @tparam Pointer Raw UObject pointer or TObjectPtr field type.
 */
template <class Pointer> struct TMerge<TArray<Pointer>>
{
	/// Data asset class.
	using T = TAssetClass<Pointer>;
	/// Array supplied by the caller.
	using Container = TArray<Pointer>;

	/** @brief Returns true only when this asset was appended.
	 * @param Items Game-owned container receiving data contributions.
	 * @param Asset Data asset supplied by the selected package.
	 * @return True when an element was added.
	 */
	static bool Add(Container& Items, FName, T* Asset)
	{
		if (Items.Contains(Asset))
		{
			return false;
		}
		Items.Add(Asset);
		return true;
	}

	/** @brief Removes at most one copy.
	 * @param Items Game-owned container receiving data contributions.
	 * @param Asset Data asset supplied by the selected package.
	 */
	static void Undo(Container& Items, FName, T* Asset)
	{
		Items.RemoveSingle(Asset);
	}
};

/** @brief Adds only unoccupied keys.
 * @tparam Pointer Raw UObject pointer or TObjectPtr field type.
 */
template <class Pointer> struct TMerge<TMap<FName, Pointer>>
{
	/// Data asset class.
	using T = TAssetClass<Pointer>;
	/// Map supplied by the caller.
	using Container = TMap<FName, Pointer>;

	/** @brief Preserves both game entries and earlier winning contributions.
	 * @param Items Game-owned container receiving data contributions.
	 * @param Id Name of the new entry.
	 * @param Asset Data asset supplied by the selected package.
	 * @return True when a new entry was added.
	 */
	static bool Add(Container& Items, FName Id, T* Asset)
	{
		if (Items.Contains(Id))
		{
			return false;
		}
		Items.Add(Id, Asset);
		return true;
	}

	/** @brief Keeps subsequent gameplay edits to the same key.
	 * @param Items Game-owned container receiving data contributions.
	 * @param Id Name of the entry to remove.
	 * @param Asset Data asset supplied by the selected package.
	 */
	static void Undo(Container& Items, FName Id, T* Asset)
	{
		if (const Pointer* Value = Items.Find(Id); Value && *Value == Asset)
		{
			Items.Remove(Id);
		}
	}
};
} // namespace Convenience

/** @brief Merges once and returns the number of additions. Existing entries
 * win.
 * @tparam Container Array or name-keyed map of data asset references.
 * @param Context Live object identifying the calling World.
 * @param Id Logical identifier within the current World.
 * @param Items Game-owned container receiving data contributions.
 * @return Number of contributions added to the container.
 */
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

/** @brief Keeps an array or name-keyed map in sync. Removal undoes only
 * entries this binding actually inserted.
 * @tparam Owner UObject class owning the field or callback.
 * @tparam Declaring Class declaring the member.
 * @tparam Container Array or name-keyed map of data asset references.
 * @param Object Live owner of the member.
 * @param Field Pointer to the member on the owning object.
 * @param Id Logical identifier within the current World.
 * @return True when the member is subscribed to contributions.
 */
template <class Owner, class Declaring, class Container>
bool BindData(Owner* Object, Container Declaring::*Field, FName Id)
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
