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
/// Publishes a non-owning view. Only the current owner can replace a live instance.
MODCONVENIENCE_API bool Offer(UObject* Owner, UObject* Instance, FName Type, void* View);
/// Native views are local to the host, never returned to a Mod receiver.
MODCONVENIENCE_API void* FindService(const UObject* Context, FName Type);
/// Withdraws an offer only when the owner and interface both match.
MODCONVENIENCE_API bool Withdraw(UObject* Owner, FName Type);
/// Replaces this owner's listener and notifies it of the current and future providers.
MODCONVENIENCE_API bool Listen(UObject* Owner, FName Type, TFunction<void(UObject&, void*)> Callback);
/// Cross-package resolution always uses the original contract, permissions and revocable binding.
MODCONVENIENCE_API TModResult<API::FObjectBinding> BindPublished(UModInstance* Consumer, FName Service, FName Type,
                                                                 const TCHAR* Signature);
/// Queues a typed, manifest-declared World offer for publication.
MODCONVENIENCE_API bool Publish(UModInstance* Owner, FName Service, UObject* Instance, FName Type,
                                const TCHAR* Signature);
} // namespace Mod::Convenience

namespace Mod
{
/// A non-owning service handle. Each access observes replacement, destruction and travel.
template <class Interface> class TService
{
public:
	/// Creates a handle with no provider.
	TService() = default;
	/// Follows the supplied context without keeping it alive.
	explicit TService(const UObject* Context) : Source(Context)
	{
	}

	/// Returns null until a provider is available. Do not cache this pointer across frames.
	Interface* Get() const
	{
		return static_cast<Interface*>(Convenience::FindService(Source.Get(), Convenience::TypeKey<Interface>()));
	}
	/// True when a matching provider is currently live.
	explicit operator bool() const
	{
		return Get() != nullptr;
	}
	/// Accesses the current provider after a successful availability check.
	Interface* operator->() const
	{
		return Get();
	}

private:
	/// Weak owner of the lookup context.
	TWeakObjectPtr<const UObject> Source;
};

/// Interface can be a C++ base of the concrete UObject. Omit it to register by concrete type.
template <class Interface = void, class T> bool ProvideService(UObject* Owner, T* Instance)
{
	using View = std::conditional_t<std::is_void_v<Interface>, T, Interface>;
	return Convenience::Offer(Owner, Instance, Convenience::TypeKey<View>(), static_cast<View*>(Instance));
}

/// Provides a reflected object without requiring a manual Get().
template <class Interface = void, class T> bool ProvideService(UObject* Owner, const TObjectPtr<T>& Instance)
{
	return ProvideService<Interface>(Owner, Instance.Get());
}

/// A handle may be acquired before any provider exists.
template <class Interface> TService<Interface> GetService(const UObject* Context)
{
	return TService<Interface>(Context);
}

/// Resolves a declared Mod dependency as a generated API view, never a native provider pointer.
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

/// Offers a generated host interface on behalf of an active, declared Mod provider.
template <class T> bool ProvideService(UModInstance* Owner, FName Service, T* Instance)
{
	using Traits = API::TBindingTraits<T>;
	return Convenience::Publish(Owner, Service, Instance, Traits::TypeId(), Traits::Signature);
}

/// Revokes the calling Mod's dynamic offer and all views issued from it.
MODCONVENIENCE_API bool RemoveService(UModInstance* Owner, FName Service);

/// Stops future access through existing handles, without destroying the provider.
template <class Interface> bool RemoveService(UObject* Owner)
{
	return Convenience::Withdraw(Owner, Convenience::TypeKey<Interface>());
}

/// Accepts a member taking Interface*, a TService<Interface>, or no arguments.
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
