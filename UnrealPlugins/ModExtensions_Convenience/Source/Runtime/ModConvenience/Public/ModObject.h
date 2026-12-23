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
/** @brief Registers the alias, optionally retaining a generated World
 * provider registration.
 * @param Owner Object whose lifetime bounds the registration.
 * @param Alias Public alias, or none to use the default lookup.
 * @param Instance Object to publish in the current World.
 * @param Type Generated provider type ID, if exported.
 * @return True when the alias and any provider are active.
 */
MODCONVENIENCE_API bool PublishObject(UObject* Owner, FName Alias, UObject* Instance, FName Type);
/** @brief Looks up a live host object. An unnamed lookup fails on
 * ambiguity.
 * @param Context Live object identifying the calling World.
 * @param Alias Public alias, or none to use the default lookup.
 * @param Class Class requested by the caller.
 * @return The sole matching instance, or null.
 */
MODCONVENIENCE_API UObject* Lookup(const UObject* Context, FName Alias, UClass* Class);
/** @brief Only concrete, game-approved, ordinary UObject classes can be
 * constructed.
 * @param Context Live object identifying the calling World.
 * @param Type Approved concrete UObject class.
 * @param Alias Public alias, or none to use the default lookup.
 * @return True when the factory is available.
 */
MODCONVENIENCE_API bool PublishFactory(UObject* Context, UClass* Type, FName Alias);
/** @brief Creates a transient instance with the requesting game object as
 * outer.
 * @param Context Live object identifying the calling World.
 * @param Requested Base class required of a factory product.
 * @param Alias Public alias, or none to use the default lookup.
 * @return A new instance, or null if no compatible factory exists.
 */
MODCONVENIENCE_API UObject* Construct(UObject* Context, UClass* Requested, FName Alias);
/** @brief Native lifetime extension is limited to host objects.
 * @param Object Object to expose, revoke or retain.
 * @return True if this object can be retained by game code.
 */
MODCONVENIENCE_API bool CanRetain(const UObject* Object);
} // namespace Mod::Convenience

namespace Mod
{
/** @brief Exposes an instance in the owner's World. Exported types also
 * register with the existing API host.
 * @tparam Pointer Raw UObject pointer or TObjectPtr field type.
 * @param Object Instance to expose under the specified alias.
 * @param Owner Object whose lifetime bounds the registration.
 * @param Alias Public alias, or none to use the default lookup.
 * @return True when the requested alias is active.
 */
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

/** @brief Uses the instance's UE name as its alias.
 * @tparam Pointer Raw UObject pointer or TObjectPtr field type.
 * @param Object Instance to expose by name.
 * @param Owner Object whose lifetime bounds the registration.
 * @return True when the object was exposed by name.
 */
template <class Pointer> bool ExposeObject(UObject* Owner, Pointer Object)
{
	return ExposeObject(Owner, NAME_None, Object);
}

/** @brief Withdraws one owner's publication and revokes the corresponding
 * generated provider.
 * @param Object Instance or factory class to withdraw.
 * @param Owner Object whose lifetime bounds the registration.
 * @return True if an alias or factory was withdrawn.
 */
MODCONVENIENCE_API bool HideObject(UObject* Owner, UObject* Object);
/** @brief Binds the player to its current World. Split-screen callers can
 * specify distinct aliases.
 * @param Player Local player to expose in its current World.
 * @param Alias Public alias, or none to use the default lookup.
 * @return True when the local player is available for lookup.
 */
MODCONVENIENCE_API bool ExposePlayer(ULocalPlayer* Player, FName Alias = NAME_None);

/** @brief Looks up a typed game-owned alias. Returns null when missing,
 * expired or incompatible.
 * @tparam T Expected UObject class.
 * @param Context Live object identifying the calling World.
 * @param Alias Public alias, or none to use the default lookup.
 * @return A live object, or null when no unique match exists.
 */
template <class T> T* FindObject(const UObject* Context, FName Alias = NAME_None)
{
	return Cast<T>(Convenience::Lookup(Context, Alias, T::StaticClass()));
}

/** @brief A revocable lookup that can outlive a particular publication.
 * @tparam T Expected UObject class.
 */
template <class T> class TObjectBinding
{
public:
	/// Creates an unbound alias.
	TObjectBinding() = default;
	/** @brief Follows the named alias or the sole compatible object.
	 * @param Context Live object identifying the calling World.
	 * @param Id Alias to follow, or none for lookup by type.
	 */
	TObjectBinding(const UObject* Context, FName Id = NAME_None) : Owner(Context), Alias(Id)
	{
	}
	/** @brief Resolves the current live object without extending its lifetime.
	 * @return Borrowed object, or null after revocation.
	 */
	T* Get() const
	{
		return Mod::FindObject<T>(Owner.Get(), Alias);
	}
	/// Reports whether the current object can be borrowed.
	explicit operator bool() const
	{
		return Get() != nullptr;
	}
	/** @brief Borrows the live object after a successful validity check.
	 * @return The current object. Check availability before access.
	 */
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

/** @brief Exposes a concrete class under its class path, or the supplied
 * stable alias.
 * @tparam T Expected UObject class.
 * @param Owner Object whose lifetime bounds the registration.
 * @param Alias Public alias, or none to use the default lookup.
 * @return True when construction of this class is enabled.
 */
template <class T> bool ExposeFactory(UObject* Owner, FName Alias = NAME_None)
{
	return Convenience::PublishFactory(Owner, T::StaticClass(), Alias);
}

/** @brief Exposes a game-selected class, including a generated Blueprint
 * class.
 * @param Owner Object whose lifetime bounds the registration.
 * @param Class Class requested by the caller.
 * @param Alias Public alias, or none to use the default lookup.
 * @return True if the selected class can be constructed.
 */
inline bool ExposeFactory(UObject* Owner, UClass* Class, FName Alias = NAME_None)
{
	return Convenience::PublishFactory(Owner, Class, Alias);
}

/** @brief Explicitly qualify as Mod::NewObject. This requires a matching
 * live factory.
 * @tparam T Expected UObject class.
 * @param Context Live object identifying the calling World.
 * @param Alias Public alias, or none to use the default lookup.
 * @return A new transient instance, or null on rejection.
 */
template <class T> T* NewObject(UObject* Context, FName Alias = NAME_None)
{
	return Cast<T>(Convenience::Construct(Context, T::StaticClass(), Alias));
}

/** @brief The returned RAII reference keeps a host object reachable until
 * released by the caller.
 * @tparam Pointer Raw UObject pointer or TObjectPtr field type.
 * @param Object Object that needs an independent strong reference.
 * @return A strong reference, empty when retention is disallowed.
 */
template <class Pointer> auto Retain(Pointer Object)
{
	using T = Convenience::TAssetClass<Pointer>;
	T* Value = Object;
	return TStrongObjectPtr<T>(Convenience::CanRetain(Value) ? Value : nullptr);
}
} // namespace Mod
