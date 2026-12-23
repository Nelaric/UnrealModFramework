// Copyright (c) 2026 Nelaric Contributors
/** @file ModService.h
 * @brief Late-bound game services and already authorized cross-Mod views.
 */
#pragma once

#include "ModAPIObject.h"
#include "ModConvenienceTypes.h"

class UModInstance;

namespace Mod::Convenience
{
/** @brief Publishes a non-owning view. Only the current owner can replace a
 * live instance.
 * @param Owner Object whose lifetime bounds the registration.
 * @param Instance Live implementation object owned by the game.
 * @param Type Identifier of the service interface.
 * @param View Adjusted pointer to the declared native interface.
 * @return True when the service is published.
 */
MODCONVENIENCE_API bool Offer(UObject* Owner, UObject* Instance, FName Type, void* View);
/** @brief Native views are local to the host, never returned to a Mod
 * receiver.
 * @param Context Live object identifying the calling World.
 * @param Type Identifier of the service interface.
 * @return Borrowed interface view, or null if not available.
 */
MODCONVENIENCE_API void* FindService(const UObject* Context, FName Type);
/** @brief Withdraws an offer only when the owner and interface both match.
 * @param Owner Object whose lifetime bounds the registration.
 * @param Type Identifier of the service interface.
 * @return True when the matching offer was withdrawn.
 */
MODCONVENIENCE_API bool Withdraw(UObject* Owner, FName Type);
/** @brief Replaces this owner's listener and notifies it of the current and
 * future providers.
 * @param Owner Object whose lifetime bounds the registration.
 * @param Type Identifier of the service interface.
 * @param Callback Method invoked on the game thread.
 * @return True if the listener is installed.
 */
MODCONVENIENCE_API bool Listen(UObject* Owner, FName Type, TFunction<void(UObject&, void*)> Callback);
/** @brief Cross-package resolution always uses the original contract,
 * permissions and revocable binding.
 * @param Consumer Live Mod instance requesting the bound view.
 * @param Service Service identifier in the package contract.
 * @param Type Generated type required by the declared dependency.
 * @param Signature Exact signature of the exported interface.
 * @return Revocable binding or an authorization or binding error.
 */
MODCONVENIENCE_API TModResult<API::FObjectBinding> BindPublished(UModInstance* Consumer, FName Service, FName Type,
                                                                 const TCHAR* Signature);
/** @brief Queues a typed, manifest-declared World offer for publication.
 * @param Instance Live implementation object owned by the game.
 * @param Owner Object whose lifetime bounds the registration.
 * @param Service Service identifier in the package contract.
 * @param Type Exported provider type identifier.
 * @param Signature Exact signature of the exported interface.
 * @return True when the offer was accepted for activation.
 */
MODCONVENIENCE_API bool Publish(UModInstance* Owner, FName Service, UObject* Instance, FName Type,
                                const TCHAR* Signature);
} // namespace Mod::Convenience

namespace Mod
{
/** @brief A non-owning service handle. Each access observes replacement,
 * destruction and travel.
 * @tparam Interface Native service interface or concrete provider class.
 */
template <class Interface> class TService
{
public:
	/// Creates a handle with no provider.
	TService() = default;
	/** @brief Follows the supplied context without keeping it alive.
	 * @param Context Live object identifying the calling World.
	 */
	explicit TService(const UObject* Context) : Source(Context)
	{
	}

	/** @brief Returns null until a provider is available. Do not cache this
	 * pointer across frames.
	 * @return Current provider, or null if no service is available.
	 */
	Interface* Get() const
	{
		return static_cast<Interface*>(Convenience::FindService(Source.Get(), Convenience::TypeKey<Interface>()));
	}
	/// True when a matching provider is currently live.
	explicit operator bool() const
	{
		return Get() != nullptr;
	}
	/** @brief Accesses the current provider after a successful availability
	 * check.
	 * @return The current interface, valid for the immediate call.
	 */
	Interface* operator->() const
	{
		return Get();
	}

private:
	/// Weak owner of the lookup context.
	TWeakObjectPtr<const UObject> Source;
};

/** @brief Interface can be a C++ base of the concrete UObject. Omit it to
 * register by concrete type.
 * @tparam Interface Native service interface or concrete provider class.
 * @tparam T Concrete service class.
 * @param Owner Object whose lifetime bounds the registration.
 * @param Instance Live implementation object owned by the game.
 * @return True when publication succeeded.
 */
template <class Interface = void, class T> bool ProvideService(UObject* Owner, T* Instance)
{
	using View = std::conditional_t<std::is_void_v<Interface>, T, Interface>;
	return Convenience::Offer(Owner, Instance, Convenience::TypeKey<View>(), static_cast<View*>(Instance));
}

/** @brief Provides a reflected object without requiring a manual Get().
 * @tparam Interface Native service interface or concrete provider class.
 * @tparam T Concrete service class.
 * @param Owner Object whose lifetime bounds the registration.
 * @param Instance Live implementation object owned by the game.
 * @return True when publication succeeded.
 */
template <class Interface = void, class T> bool ProvideService(UObject* Owner, const TObjectPtr<T>& Instance)
{
	return ProvideService<Interface>(Owner, Instance.Get());
}

/** @brief A handle may be acquired before any provider exists.
 * @tparam Interface Native service interface or concrete provider class.
 * @param Context Live object identifying the calling World.
 * @return Handle that resolves providers at each access.
 */
template <class Interface> TService<Interface> GetService(const UObject* Context)
{
	return TService<Interface>(Context);
}

/** @brief Resolves a declared Mod dependency as a generated API view, never
 * a native provider pointer.
 * @tparam T Concrete service class.
 * @param Service Service identifier in the package contract.
 * @param Consumer Live Mod instance requesting the bound view.
 * @return A generated view or a service resolution error.
 */
template <class T> TModResult<FModRuntimeObject<T>> GetService(UModInstance* Consumer, FName Service)
{
	using Traits = API::TBindingTraits<T>;
	using Result = TModResult<FModRuntimeObject<T>>;
	auto Binding = Convenience::BindPublished(Consumer, Service, Traits::TypeId(), Traits::Signature);
	if (!Binding.IsSuccess())
	{
		return Result::Failure(Binding.GetError());
	}
	return Result::Success(API::FViewFactory::Make<T>(MoveTemp(Binding.GetValue())));
}

/** @brief Offers a generated host interface on behalf of an active,
 * declared Mod provider.
 * @tparam T Concrete service class.
 * @param Service Service identifier in the package contract.
 * @param Instance Live implementation object owned by the game.
 * @param Owner Active Mod declaring the service.
 * @return True when accepted for publication.
 */
template <class T> bool ProvideService(UModInstance* Owner, FName Service, T* Instance)
{
	using Traits = API::TBindingTraits<T>;
	return Convenience::Publish(Owner, Service, Instance, Traits::TypeId(), Traits::Signature);
}

/** @brief Revokes the calling Mod's dynamic offer and all views issued from
 * it.
 * @param Service Service identifier in the package contract.
 * @param Owner Mod that published this service.
 * @return True if the caller owned the withdrawn offer.
 */
MODCONVENIENCE_API bool RemoveService(UModInstance* Owner, FName Service);

/** @brief Stops future access through existing handles, without destroying
 * the provider.
 * @tparam Interface Native service interface or concrete provider class.
 * @param Owner Object whose lifetime bounds the registration.
 * @return True if the owner withdrew the service.
 */
template <class Interface> bool RemoveService(UObject* Owner)
{
	return Convenience::Withdraw(Owner, Convenience::TypeKey<Interface>());
}

/** @brief Accepts a member taking Interface*, a TService<Interface>, or no
 * arguments.
 * @tparam Interface Native service interface or concrete provider class.
 * @tparam Owner UObject class owning the field or callback.
 * @tparam Method Game-thread member callback type.
 * @param Object Object receiving the availability notification.
 * @param Callback Method invoked on the game thread.
 * @return True when the listener was installed.
 */
template <class Interface, class Owner, class Method> bool WhenServiceAvailable(Owner* Object, Method Callback)
{
	if (!Callback)
	{
		return false;
	}
	return Convenience::Listen(Object, Convenience::TypeKey<Interface>(),
	                           [Callback](UObject& Live, void* View)
	                           {
		                           Owner& Target = static_cast<Owner&>(Live);
		                           if constexpr (std::is_invocable_v<Method, Owner&, Interface*>)
		                           {
			                           (Target.*Callback)(static_cast<Interface*>(View));
		                           }
		                           else if constexpr (std::is_invocable_v<Method, Owner&, TService<Interface>>)
		                           {
			                           (Target.*Callback)(GetService<Interface>(&Target));
		                           }
		                           else
		                           {
			                           (Target.*Callback)();
		                           }
	                           });
}
} // namespace Mod
