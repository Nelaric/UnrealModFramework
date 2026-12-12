// Copyright (c) 2026 Nelaric Contributors
/** @file ModAPIRegistryState.h
 * @brief Defines shared registry and binding data for ModAPI implementations.
 * @details These handles are issued and checked on the Game Thread.
 */
#pragma once

#include "ModAPIRegistry.h"
#include "UObject/ObjectKey.h"

namespace Mod::API
{
/// Shared revocation flag retained by a registration and its users.
struct FRegistrationState
{
	/// Cleared by the RAII registration or by generated host teardown.
	bool bActive = true;
};

/// World or local player identity issued by one registry.
struct FScopeState
{
	/// Cleared when the scope is closed or its World is cleaned up.
	bool bActive = true;
	/// Selects World access or access tied to a specific local player.
	EScope Kind = EScope::World;
	/// World whose cleanup invalidates this scope.
	TWeakObjectPtr<UWorld> World;
	/// Local player that must still be valid for a Player scope.
	TWeakObjectPtr<ULocalPlayer> Player;
	/// Parent World scope of a local player. Empty for a World scope.
	TSharedPtr<FScopeState> Parent;
	/// Weak issuer prevents a scope from extending registry lifetime.
	TWeakPtr<FRegistryState> Registry;
};

/// Capability and scope identity used to authorize a bound caller.
struct FCallerState
{
	/// Cleared by RevokeCaller independently of the scope.
	bool bActive = true;
	/// Identifies the World and optional player for this caller.
	TSharedPtr<FScopeState> Scope;
	/// Unset when the caller may use all permissions on its published views.
	TOptional<TSet<FName>> Permissions;
	/// Registry that issued the caller.
	TWeakPtr<FRegistryState> Registry;
};

/// Registered view descriptor and its Blueprint call cache.
struct FTypeState : FRegistrationState
{
	/// Owns the exported type identity, signature and call table.
	FTypeDescriptor Descriptor;
	/// Tracks the exported member IDs checked for duplicates at registration.
	TSet<FName> ExportIds;
	/// Caches reflected calls against the concrete receiver class.
	TMap<FObjectKey, TArray<TSharedPtr<const FBlueprintCall>>> BlueprintCalls;
};

/// Explicit provider registration for one type, name and scope.
struct FProviderState : FRegistrationState
{
	/// Service name, or None for the default provider.
	FName Service;
	/// Allows staged services to bind before World BeginPlay.
	bool bAllowBeforeBeginPlay = false;
	/// Owning extension World when invocation is managed by a service.
	TWeakPtr<FModExtensionWorld> ExtensionWorld;
	/// Keeps managed invocation rules after ExtensionWorld expires.
	bool bManagedService = false;
	/// Exact scope in which this registration can be found.
	TSharedPtr<FScopeState> Scope;
	/// Published descriptor against which the provider was registered.
	TSharedPtr<FTypeState> Type;
	/// Weak target remains game-owned throughout registration.
	TWeakObjectPtr<UObject> Object;
};

/// Shared storage behind the API registry and its opaque handles.
struct FRegistryState
{
	/// Cleared before registry destruction invalidates outstanding handles.
	bool bActive = true;
	/// Registered descriptors keyed by published type ID.
	TMap<FName, TSharedPtr<FTypeState>> Types;
	/// Explicit registrations in insertion order.
	TArray<TSharedPtr<FProviderState>> Providers;
	/// Issued World and Player scopes, including closed scopes awaiting pruning.
	TArray<TSharedPtr<FScopeState>> Scopes;
	/// Revokes scopes when their World is cleaned up.
	FDelegateHandle CleanupHandle;
};

/// Binds a published view and caller to a weak Unreal object.
struct FBindingState
{
	/// Retained so a binding can observe registry shutdown.
	TSharedPtr<FRegistryState> Registry;
	/// Authorization identity used for every call through this view.
	TSharedPtr<FCallerState> Caller;
	/// Scope of the receiver, possibly the caller's parent World.
	TSharedPtr<FScopeState> Scope;
	/// View whose signature and call table this binding exposes.
	TSharedPtr<FTypeState> Type;
	/// Optional provider whose revocation invalidates this binding.
	TSharedPtr<FProviderState> Provider;
	/// Borrowed game object, checked again when the binding is used.
	TWeakObjectPtr<UObject> Object;
	/// Disallows calls that require a writable view.
	bool bReadOnly = false;
	/// Requires the callback frame's lifetime token to stay alive.
	bool bBorrowed = false;
	/// Allows a World-owned plain UObject without its own GetWorld.
	bool bWorldOwned = false;
	/// Expires when the dispatch frame that lent the object returns.
	TWeakPtr<const uint8> BorrowLifetime;
};

/// Shares binding rules between C++ API handles and native tokens.
namespace Private
{
/** @brief Checks the caller, its issuing registry and its scope lifetime.
 * @param Registry Registry in which the caller will be used.
 * @param Caller Caller state to check.
 * @return True when the caller is usable in this registry.
 */
bool CallerAlive(const TSharedPtr<FRegistryState>& Registry, const TSharedPtr<FCallerState>& Caller);
/** @brief Resolves a registered type ID while ignoring revoked descriptors.
 * @param Registry Registry containing the type descriptors.
 * @param TypeId Identifier of the requested type.
 * @pre The registry storage remains alive for use of the returned pointer.
 * @return Borrowed map entry, or nullptr when the ID has no active view.
 */
const TSharedPtr<FTypeState>* FindActiveType(const FRegistryState& Registry, FName TypeId);
/** @brief Selects where to search for a provider from an authorized scope.
 * @param ProviderScope Scope required by the provider type.
 * @param CallerScope Scope in which the caller was authorized.
 * @pre CallerScope is live. A Player scope has a parent World scope.
 * @return The parent for World views, or the caller's own scope otherwise.
 */
const TSharedPtr<FScopeState>& SelectProviderScope(EScope ProviderScope, const TSharedPtr<FScopeState>& CallerScope);
/** @brief Finds the first active registration for the exact provider key.
 * @param Registry Registry containing the provider registrations.
 * @param Service Name of the service to resolve.
 * @param Type Active type descriptor of the requested service.
 * @param Scope Scope selected for the provider lookup.
 * @pre The caller has selected the type and scope for this lookup.
 * @return The registration or an empty pointer. The object may have expired.
 */
TSharedPtr<FProviderState> FindActiveProvider(const FRegistryState& Registry, const FName Service,
                                              const TSharedPtr<FTypeState>& Type, const TSharedPtr<FScopeState>& Scope);
/** @brief Constructs a binding record before its lifetime and object checks.
 * @param Registry Registry that issued the caller and type.
 * @param Caller Caller for which the binding is created.
 * @param Scope Scope to which the target is bound.
 * @param Type Descriptor of the target interface.
 * @param Object Object referenced weakly by the binding.
 * @param Provider Provider registration, or nullptr for a direct binding.
 * @pre Registry, Caller, Scope and Type were resolved by the entry point.
 * @return An unpublished binding to the weak target and its provider.
 */
TSharedPtr<FBindingState> MakeBinding(const TSharedPtr<FRegistryState>& Registry,
                                      const TSharedPtr<FCallerState>& Caller, const TSharedPtr<FScopeState>& Scope,
                                      const TSharedPtr<FTypeState>& Type, UObject* Object,
                                      TSharedPtr<FProviderState> Provider = nullptr);
/** @brief Checks thread, binding lifetime, scope and receiver in that order.
 * @return The first failure, or None while those guarantees hold.
 * @param Binding Binding record to validate.
 * @note Recheck after a callback or another operation that can change
 * registry state or the target's lifetime.
 */
EError CheckBinding(const TSharedPtr<FBindingState>& Binding);
/// Drops native contexts whose callers can no longer use the registry.
void PruneNativeContexts();
} // namespace Private
} // namespace Mod::API
