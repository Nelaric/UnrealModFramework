// Copyright (c) 2026 Nelaric Contributors
/** @file ModAPIRegistry.h
 * @brief Declares registration and resolution for generated API tables.
 * @details Part of the ModAPI module.
 */
#pragma once

#include "ModAPIBlueprint.h"
#include "ModAPIObject.h"
#include "ModAPIProjectedCalls.h"
#include "Misc/Optional.h"
#include "UObject/SoftObjectPath.h"

class ULocalPlayer;
class UModAPIHostSubsystem;
class UWorld;

namespace Mod::API
{
struct FRegistryState;
struct FScopeState;
struct FCallerState;
struct FRegistrationState;

/// Supported scope kinds for the synchronous UObject backend.
enum class EScope : uint8
{
	/// An object belonging to a live world.
	World,
	/// A provider belonging to a particular local player and world.
	Player,
};

/// A generated definition for registration and compatibility checks.
struct FAPIDescriptor
{
	/// Stable export ID.
	const TCHAR* ExportId;
	/// Declared export version.
	const TCHAR* ExportVersion;
	/// Normalized generated signature.
	const TCHAR* Signature;
};

/// One generated object type and its immutable calling table.
struct FTypeDescriptor
{
	/// Stable source type identity.
	FName TypeId;
	/// Actual host class.
	UClass* Class = nullptr;
	/// Required object scope.
	EScope Scope = EScope::World;
	/// Generated calling table signature.
	FString Signature;
	/// Module-owned table; valid until registration is revoked.
	FPublishedCalls Calls;
	/// Definitions owned by this type.
	TArray<FAPIDescriptor> APIs;
	/// Permits non-actor objects with no world in a world-bound view.
	bool bAllowWorldless = false;
	/// Preserves read-only authority when this full view is projected.
	bool bFullView = false;
	/// Resolves this player-scoped service from the chosen local player.
	bool bLocalPlayerSubsystem = false;
	/// Module-owned reflection descriptions for Blueprint methods.
	TConstArrayView<FBlueprintFunction> BlueprintFunctions;
	/// Cooked class identity resolved when a Blueprint provider is registered.
	FSoftClassPath BlueprintClass;
};

/** @brief Owns revocation of a generated type or provider registration.
 * @par Lifetime
 * Reset or destroy a live registration on the Game Thread before the
 * module that owns its generated table unloads.
 */
class MODAPI_API FRegistration
{
public:
	/// Creates an empty registration.
	FRegistration() = default;
	/// Revokes the registration.
	~FRegistration();
	/** @brief Transfers registration ownership.
	 * @param Other The previous owner.
	 */
	FRegistration(FRegistration&& Other) noexcept;
	/** @brief Transfers registration ownership and revokes the previous value.
	 * @param Other The previous owner.
	 * @return This registration.
	 */
	FRegistration& operator=(FRegistration&& Other) noexcept;
	/// Revokes all bindings derived from this registration on the game thread.
	void Reset();

private:
	/// Initializes a registration for the generated API and extension runtime.
	FRegistration(const FRegistration&) = delete;
	/** @brief Assigns the state of another registration.
	 * @return Reference to the operator.
	 */
	FRegistration& operator=(const FRegistration&) = delete;

	friend class FRegistry;
	friend class FGeneratedHostRegistration;
	/// Shared state state used by the registration.
	TSharedPtr<FRegistrationState> State;
};

/// A host-issued scope; a player scope also references its world scope.
class FScope
{
private:
	friend class FRegistry;
	/// Shared state state used by the scope.
	TSharedPtr<FScopeState> State;
};

/// A host-issued caller identity and permission grant.
class FCaller
{
public:
	/** @brief Compare the identities behind two issued caller handles.
	 * @param Other Caller handle to compare with this one.
	 * @return Whether both handles refer to the same issued caller, including
	 * during cleanup.
	 */
	bool IsSameCaller(const FCaller& Other) const
	{
		return State.IsValid() && State == Other.State;
	}

private:
	friend class FRegistry;
	friend struct FHostAccess;
	friend struct FNativeAccess;
	/// Shared state state used by the caller.
	TSharedPtr<FCallerState> State;
};

/** @brief Host lifetime policy for one registered service.
 * @details ModAPI checks the binding and permissions before entering. A
 * successful entry stays live until the generated call's guard releases it
 * on the Game Thread.
 */
class MODAPI_API IServiceScope
{
public:
	/// Releases the host's scope after its last live invocation.
	virtual ~IServiceScope() = default;
	/** @brief Admits a caller and pins one synchronous dispatch.
	 * @param Caller Validated caller of the bound service.
	 * @return False without acquiring a dispatch when the host cannot accept
	 * the call.
	 */
	virtual bool TryEnterService(const FCaller& Caller) = 0;
	/// Release one successful entry and complete any deferred shutdown.
	virtual void FinishDispatch() = 0;
};

/** @brief Owns the generated types, scopes and callers for a host session.
 * @par Threading
 * Use the Game Thread. Closing a scope, caller or registration can
 * revoke existing bindings even while their wrapper objects remain live.
 */
class MODAPI_API FRegistry
{
public:
	/// Creates a registry on the game thread.
	FRegistry();
	/// Revokes all derived bindings on the game thread.
	~FRegistry();
	/** @brief Registers one generated type and its concrete calling table.
	 * @param Descriptor Type identity, signature and module-owned table.
	 * The table and reflected parameter descriptions must remain live
	 * until the registration is revoked.
	 * @return A revocation token, or a registration error.
	 */
	TModResult<FRegistration> RegisterType(FTypeDescriptor Descriptor);
	/** @brief Opens a scope for a live world.
	 * @param World The world owned by the host.
	 * @return A scope, or an argument error.
	 */
	TModResult<FScope> OpenWorldScope(UWorld* World);
	/** @brief Opens a local player scope in a particular world.
	 * @param Player The explicit local player.
	 * @param WorldScope The parent world scope.
	 * @return A scope, or a scope error.
	 */
	TModResult<FScope> OpenPlayerScope(ULocalPlayer* Player, const FScope& WorldScope);
	/** @brief Closes a scope and invalidates its bindings.
	 * @param Scope A scope issued by this registry.
	 * @return Success or a caller/thread error.
	 */
	TModResult<void> CloseScope(const FScope& Scope);
	/** @brief Issues a caller with explicit host-granted permissions.
	 * @param Scope The caller's world or player scope.
	 * @param Permissions Explicit host grants. An empty set grants none.
	 * @return A caller, or a scope error.
	 */
	TModResult<FCaller> CreateCaller(const FScope& Scope, TSet<FName> Permissions);
	/** @brief Revokes a caller and all views issued to it.
	 * @param Caller A caller issued by this registry.
	 * @return Success or a caller/thread error.
	 */
	TModResult<void> RevokeCaller(const FCaller& Caller);
	/** @brief Registers an explicit service instance in a scope.
	 * @param TypeId The generated source type.
	 * @param Scope The provider's scope.
	 * @param Instance A non-owned instance managed by the game.
	 * @return A registration token, or a compatibility/scope error.
	 */
	TModResult<FRegistration> RegisterProvider(FName TypeId, const FScope& Scope, UObject* Instance);
	/** @brief Binds a registered provider once for a caller.
	 * @param TypeId The expected source type.
	 * @param Signature The compiled generated table signature.
	 * @param Caller The host-issued caller.
	 * @return An opaque binding, or a compatibility/provider error.
	 * @details A player caller can bind a World provider in its parent World.
	 */
	TModResult<FObjectBinding> BindProvider(FName TypeId, const TCHAR* Signature, const FCaller& Caller);

public:
	/** @brief Registers a named provider that is ready to serve calls.
	 * @param Service Published service ID.
	 * @param TypeId Published World interface type.
	 * @param Signature Expected generated table signature.
	 * @param Scope World scope issued by this registry.
	 * @param Instance Game-owned provider to keep live until withdrawal.
	 * @param World Optional World dispatch state for a managed service.
	 * @return A revocation token or a thread, type or scope error.
	 */
	TModResult<FRegistration> RegisterService(FName Service, FName TypeId, const TCHAR* Signature, const FScope& Scope,
	                                          UObject* Instance, TWeakPtr<IServiceScope> World = {});
	/** @brief Registers a provider while its staged World is preparing.
	 * @param Service Published service ID.
	 * @param TypeId Published World interface type.
	 * @param Signature Expected generated table signature.
	 * @param Scope World scope issued by this registry.
	 * @param Instance Game-owned provider, which may be before BeginPlay.
	 * @param World Managed World dispatch state for the staged service.
	 * @return A revocation token or a thread, type or scope error.
	 */
	TModResult<FRegistration> RegisterStagedService(FName Service, FName TypeId, const TCHAR* Signature,
	                                                const FScope& Scope, UObject* Instance,
	                                                TWeakPtr<IServiceScope> World);
	/** @brief Whether an active World type matches this generated signature.
	 * @param TypeId Published type identifier used to select the matching
	 * contract.
	 * @param Signature Generated signature used to check contract compatibility.
	 * @return True when the service type condition holds.
	 */
	bool HasServiceType(FName TypeId, const TCHAR* Signature) const;

	/** @brief Look up the exact World service table approved by the game.
	 * @param TypeId Published object type.
	 * @param Signature Host table identity.
	 * @return Borrowed descriptor until the next registry mutation, null for a
	 * mismatch.
	 */
	const FTypeDescriptor* FindServiceType(FName TypeId, const TCHAR* Signature) const;
	/** @brief Projects a payload object as a read-only World binding.
	 * @param Caller Host-issued identity receiving the view.
	 * @param Object Live World object supplied in the payload.
	 * @param TypeId Published type of the projected value.
	 * @param Signature Expected generated calling-table signature.
	 * @return A read-only view or a validation error.
	 * @details The dispatcher may shorten the view to a callback lifetime.
	 */
	TModResult<FObjectBinding> BindPayload(const FCaller& Caller, UObject& Object, FName TypeId,
	                                       const TCHAR* Signature);
	/** @brief Projects a host-approved object into the caller's World.
	 * @param Caller Host-issued identity receiving the projection.
	 * @param Object Live object approved by the host.
	 * @param TypeId Published World type of the view.
	 * @param Signature Expected generated calling-table signature.
	 * @param bReadOnly Whether to forbid mutable calls through this view.
	 * @param bWorldOwned Whether a direct World outer can establish scope
	 * for an object that does not report its own World.
	 * @return A checked view or a thread, scope, type or lifetime error.
	 */
	TModResult<FObjectBinding> BindWorldObject(const FCaller& Caller, UObject& Object, FName TypeId,
	                                           const TCHAR* Signature, bool bReadOnly, bool bWorldOwned = false);
	/** @brief Returns the registered World projection class to host code.
	 * @param TypeId Published type identifier used to select the matching
	 * contract.
	 * @param OutSignature Destination for the signature.
	 * @return The world type, or nullptr if unavailable.
	 */
	UClass* FindWorldType(FName TypeId, FString& OutSignature) const;
	/** @brief Reads an exported Blueprint World type without loading its class.
	 * @param TypeId Published type identifier used to select the matching
	 * contract.
	 * @param OutSignature Destination for the signature.
	 * @return Soft class path result for blueprint world type.
	 */
	FSoftClassPath FindBlueprintWorldType(FName TypeId, FString& OutSignature) const;
	/** @brief Borrows a local-player provider signature until its type is revoked.
	 * @param TypeId Published type identifier used to select the matching
	 * contract.
	 * @return Text result for local player signature.
	 */
	const FString* FindLocalPlayerSignature(FName TypeId) const;
	/** @brief Binds a named service in the caller's authorized scope.
	 * @param Service Published service ID, which must be nonempty.
	 * @param TypeId Expected public interface of the service.
	 * @param Signature Expected generated calling-table signature.
	 * @param Caller Host-issued identity to bind.
	 * @return A revocable binding or a compatibility or lifetime error.
	 */
	TModResult<FObjectBinding> BindService(FName Service, FName TypeId, const TCHAR* Signature, const FCaller& Caller);

private:
	/** @brief Installs an instance under its published service signature and
	 * scope.
	 * @param Service Service supplied for the current operation.
	 * @param TypeId Published type identifier used to select the matching
	 * contract.
	 * @param Signature Generated signature used to check contract compatibility.
	 * @param Scope Scope supplied for the current operation.
	 * @param Instance Instance supplied for the current operation.
	 * @param bAllowBeforeBeginPlay Whether to apply the allow before begin play
	 * behavior.
	 * @param World World whose extension or API state is being accessed.
	 * @return Registration that controls provider lifetime, or an API error.
	 */
	TModResult<FRegistration> RegisterProvider(FName Service, FName TypeId, const TCHAR* Signature, const FScope& Scope,
	                                           UObject* Instance, bool bAllowBeforeBeginPlay = false,
	                                           TWeakPtr<IServiceScope> World = {});
	/** @brief Resolves a service for a caller that satisfies its access rules.
	 * @param Service Service supplied for the current operation.
	 * @param TypeId Published type identifier used to select the matching
	 * contract.
	 * @param Signature Generated signature used to check contract compatibility.
	 * @param Caller Caller supplied for the current operation.
	 * @return Authorized object binding, or the reported scope or binding error.
	 */
	TModResult<FObjectBinding> BindProvider(FName Service, FName TypeId, const TCHAR* Signature, const FCaller& Caller);
	/// Initializes a registry for the generated API and extension runtime.
	FRegistry(const FRegistry&) = delete;
	/** @brief Assigns the state of another registry.
	 * @return Reference to the operator.
	 */
	FRegistry& operator=(const FRegistry&) = delete;

	friend struct FNativeAccess;
	friend class ::UModAPIHostSubsystem;
	/** @brief Creates a caller limited to the specified scope and permissions.
	 * @param Scope Scope supplied for the current operation.
	 * @param Permissions Permissions supplied for the current operation.
	 * @return Result containing the caller or an API error.
	 */
	TModResult<FCaller> CreateCallerWithPermissions(const FScope& Scope, TOptional<TSet<FName>> Permissions);
	/** @brief Installs the provider registered for a local player API type.
	 * @param TypeId Published type identifier used to select the matching
	 * contract.
	 * @param Scope Scope supplied for the current operation.
	 * @return Result containing the registration or an API error.
	 */
	TModResult<FRegistration> RegisterLocalPlayerProvider(FName TypeId, const FScope& Scope);
	/// Shared state state used by the registry.
	TSharedPtr<FRegistryState> State;
};
/** @brief Binds a generated service view once for a host-issued caller.
 * @tparam T The actual source service type.
 * @param Registry The session registry.
 * @param Caller The host-issued identity and grants.
 * @return A typed service view or a binding error.
 */
template <class T> auto BindView(FRegistry& Registry, const FCaller& Caller)
{
	using FView = FModRuntimeObject<T>;
	auto Binding = Registry.BindProvider(TBindingTraits<T>::TypeId(), TBindingTraits<T>::Signature, Caller);
	if (!Binding.IsSuccess())
	{
		return TModResult<FView>::Failure(Binding.GetError());
	}
	return TModResult<FView>::Success(FViewFactory::Make<T>(MoveTemp(Binding.GetValue())));
}
} // namespace Mod::API
