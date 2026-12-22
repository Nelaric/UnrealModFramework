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
/// Deduces the asset class for both raw and reflected strong UE pointers.
template <class T> struct TAsset;
/// Raw UObject pointer specialization.
template <class T> struct TAsset<T*>
{
	/// Native class of the referenced asset.
	using Type = T;
};
/// Reflected UObject pointer specialization.
template <class T> struct TAsset<TObjectPtr<T>>
{
	/// Native class of the referenced asset.
	using Type = T;
};
/// Removes the pointer wrapper from an asset declaration.
template <class T> using TAssetClass = typename TAsset<T>::Type;

/// Identifies a native type consistently across callers in the same build without C++ RTTI.
template <class T> const TCHAR* TypeName()
{
#if defined(_MSC_VER)
	static const FString Name = UTF8_TO_TCHAR(__FUNCSIG__);
#else
	static const FString Name = UTF8_TO_TCHAR(__PRETTY_FUNCTION__);
#endif
	return *Name;
}

/// Identifies native types even when they do not have a UClass.
template <class T> FName TypeKey()
{
	static const FName Key(TypeName<T>());
	return Key;
}

/// A binding is invoked only with its live owner on the game thread.
using FMemberAction = TFunction<void(UObject&)>;

/** @brief Subscribe an existing field to the selected World content.
 * @details Member is an identity only, never dereferenced. Rebinding a member
 * restores its original state first. Install returns a per-owner undo action.
 */
MODCONVENIENCE_API bool BindMember(UObject* Owner, const void* Member, FName Id,
                                   TFunction<FMemberAction(UObject&)> Install);

/// Drops one member subscription and restores the original value if still bound.
MODCONVENIENCE_API bool UnbindMember(UObject* Owner, const void* Member);
} // namespace Mod::Convenience

namespace Mod
{
/// Stops a persistent resource or data binding. The owner must still be live.
template <class Owner, class Declaring, class Value> bool UnbindContent(Owner* Object, Value Declaring::* Field)
{
	return IsInGameThread() && IsValid(Object) && Field && Convenience::UnbindMember(Object, &(Object->*Field));
}
} // namespace Mod
