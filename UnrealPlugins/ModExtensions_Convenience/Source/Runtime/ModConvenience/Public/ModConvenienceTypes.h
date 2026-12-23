// Copyright (c) 2026 Nelaric Contributors
/** @file ModConvenienceTypes.h
 * @brief Common type deduction and weak member binding utilities.
 */
#pragma once

#include "CoreMinimal.h"
#include "UObject/StrongObjectPtr.h"
#include <type_traits>

namespace Mod::Convenience
{
/** @brief Deduces the asset class for both raw and reflected strong UE
 * pointers.
 * @tparam T Type being identified or unwrapped.
 */
template <class T> struct TAsset;
/** @brief Raw UObject pointer specialization.
 * @tparam T Type being identified or unwrapped.
 */
template <class T> struct TAsset<T*>
{
	/// Native class of the referenced asset.
	using Type = T;
};
/** @brief Reflected UObject pointer specialization.
 * @tparam T Type being identified or unwrapped.
 */
template <class T> struct TAsset<TObjectPtr<T>>
{
	/// Native class of the referenced asset.
	using Type = T;
};
/// Removes the pointer wrapper from an asset declaration.
template <class T> using TAssetClass = typename TAsset<T>::Type;

/** @brief Identifies a native type consistently across callers in the same
 * build without C++ RTTI.
 * @tparam T Type being identified or unwrapped.
 * @return Stable text for the lifetime of this build.
 */
template <class T> const TCHAR* TypeName()
{
#if defined(_MSC_VER)
	static const FString Name = UTF8_TO_TCHAR(__FUNCSIG__);
#else
	static const FString Name = UTF8_TO_TCHAR(__PRETTY_FUNCTION__);
#endif
	return *Name;
}

/** @brief Identifies native types even when they do not have a UClass.
 * @tparam T Type being identified or unwrapped.
 * @return Shared lookup key for this native type.
 */
template <class T> FName TypeKey()
{
	static const FName Key(TypeName<T>());
	return Key;
}

/// A binding is invoked only with its live owner on the game thread.
using FMemberAction = TFunction<void(UObject&)>;

/** @brief Subscribe an existing field to the selected World content.
 * @details Member is an identity only, never dereferenced. Rebinding a
 * member restores its original state first. Install returns a per-owner
 * undo action.
 * @param Member Address identifying a field on the owner.
 * @param Owner Object whose lifetime bounds the registration.
 * @param Id Logical identifier within the current World.
 * @param Install Applies a selection and returns its undo operation.
 * @return True when the field is subscribed.
 */
MODCONVENIENCE_API bool BindMember(UObject* Owner, const void* Member, FName Id,
                                   TFunction<FMemberAction(UObject&)> Install);

/** @brief Drops one member subscription and restores the original value if
 * still bound.
 * @param Member Address identifying a field on the owner.
 * @param Owner Object whose lifetime bounds the registration.
 * @return True when the subscription existed.
 */
MODCONVENIENCE_API bool UnbindMember(UObject* Owner, const void* Member);
} // namespace Mod::Convenience

namespace Mod
{
/** @brief Stops a persistent resource or data binding. The owner must still
 * be live.
 * @tparam Owner UObject class owning the field or callback.
 * @tparam Declaring Class declaring the member.
 * @tparam Value Type of the bound field.
 * @param Object Live owner of the member.
 * @param Field Pointer to the member on the owning object.
 * @return True if this field had a binding.
 */
template <class Owner, class Declaring, class Value> bool UnbindContent(Owner* Object, Value Declaring::*Field)
{
	return IsInGameThread() && IsValid(Object) && Field && Convenience::UnbindMember(Object, &(Object->*Field));
}
} // namespace Mod
