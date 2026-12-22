// Copyright (c) 2026 Nelaric Contributors
/** @file ModObject.h
 * @brief Non-owning World aliases and explicitly enabled UObject factories.
 */
#pragma once

#include "ModAPIObject.h"
#include "ModConvenienceTypes.h"

class ULocalPlayer;

namespace Mod::Convenience
{
/// Registers the alias, optionally retaining a generated World provider registration.
MODCONVENIENCE_API bool PublishObject(UObject* Owner, FName Alias, UObject* Instance, FName Type);
/// Looks up a live host object. An unnamed lookup fails on ambiguity.
MODCONVENIENCE_API UObject* Lookup(const UObject* Context, FName Alias, UClass* Class);
/// Only concrete, game-approved, ordinary UObject classes can be constructed.
MODCONVENIENCE_API bool PublishFactory(UObject* Context, UClass* Type, FName Alias);
/// Creates a transient instance with the requesting game object as outer.
MODCONVENIENCE_API UObject* Construct(UObject* Context, UClass* Requested, FName Alias);
/// Native lifetime extension is limited to host objects.
MODCONVENIENCE_API bool CanRetain(const UObject* Object);
} // namespace Mod::Convenience

namespace Mod
{
/// Exposes an instance in the owner's World. Exported types also register with the existing API host.
template <class Pointer> bool ExposeObject(UObject* Owner, FName Alias, Pointer Object)
{
	using T = Convenience::TAssetClass<Pointer>;
	FName Type;
	if constexpr (requires { API::TBindingTraits<T>::TypeId(); })
	{
		Type = API::TBindingTraits<T>::TypeId();
	}
	return Convenience::PublishObject(Owner, Alias, Object, Type);
}

/// Uses the instance's UE name as its alias.
template <class Pointer> bool ExposeObject(UObject* Owner, Pointer Object)
{
	return ExposeObject(Owner, NAME_None, Object);
}

/// Withdraws one owner's publication and revokes the corresponding generated provider.
MODCONVENIENCE_API bool HideObject(UObject* Owner, UObject* Object);
/// Binds the player to its current World. Split-screen callers can specify distinct aliases.
MODCONVENIENCE_API bool ExposePlayer(ULocalPlayer* Player, FName Alias = NAME_None);

/// Looks up a typed game-owned alias. Returns null when missing, expired or incompatible.
template <class T> T* FindObject(const UObject* Context, FName Alias = NAME_None)
{
	return Cast<T>(Convenience::Lookup(Context, Alias, T::StaticClass()));
}

/// A revocable lookup that can outlive a particular publication.
template <class T> class TObjectBinding
{
public:
	/// Creates an unbound alias.
	TObjectBinding() = default;
	/// Follows the named alias or the sole compatible object.
	TObjectBinding(const UObject* Context, FName Id = NAME_None) : Owner(Context), Alias(Id)
	{
	}
	/// Resolves the current live object without extending its lifetime.
	T* Get() const
	{
		return Mod::FindObject<T>(Owner.Get(), Alias);
	}
	/// Reports whether the current object can be borrowed.
	explicit operator bool() const
	{
		return Get() != nullptr;
	}
	/// Borrows the live object after a successful validity check.
	T* operator->() const
	{
		return Get();
	}

private:
	/// Weak source of the query's World.
	TWeakObjectPtr<const UObject> Owner;
	/// A game-defined name, or none for an unambiguous type lookup.
	FName Alias;
};

/// Exposes a concrete class under its class path, or the supplied stable alias.
template <class T> bool ExposeFactory(UObject* Owner, FName Alias = NAME_None)
{
	return Convenience::PublishFactory(Owner, T::StaticClass(), Alias);
}

/// Exposes a game-selected class, including a generated Blueprint class.
inline bool ExposeFactory(UObject* Owner, UClass* Class, FName Alias = NAME_None)
{
	return Convenience::PublishFactory(Owner, Class, Alias);
}

/// Explicitly qualify as Mod::NewObject. This requires a matching live factory.
template <class T> T* NewObject(UObject* Context, FName Alias = NAME_None)
{
	return Cast<T>(Convenience::Construct(Context, T::StaticClass(), Alias));
}

/// The returned RAII reference keeps a host object reachable until released by the caller.
template <class Pointer> auto Retain(Pointer Object)
{
	using T = Convenience::TAssetClass<Pointer>;
	T* Value = Object;
	return TStrongObjectPtr<T>(Convenience::CanRetain(Value) ? Value : nullptr);
}
} // namespace Mod
