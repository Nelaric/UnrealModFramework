// Copyright (c) 2026 Nelaric Contributors
/** @file ModEnvironmentHost.h
 * @brief Private Game Thread bridge between one pinned Mod and its game.
 */
#pragma once

#include "ModAPIRegistry.h"
#include "ModEnv.h"
#include "ModExtension.h"
#include "ModLoader.h"
#include "UObject/StrongObjectPtr.h"

class UGameInstance;
struct FModExtensionWorld;

/** @brief Per-package host bindings. Instance IDs are local to their owning
 * environment.
 */
namespace Mod::Extension
{
class FModObjectAccess;
class FModProgram;

/** @brief Map an exact SDK callback stage to a game channel phase.
 * @param Stage Case-sensitive stage name from a callback description.
 * @return The matching phase, or unset for lifecycle or unknown names.
 */
TOptional<EStage> ChannelStage(const FString& Stage);

/** @brief Check a callback phase at admission and registration.
 * @param Definition Game publication for the requested channel.
 * @param Stage Phase requested by the implementation.
 * @return True for the Event phase of an event or an enabled hook phase.
 */
bool SupportsStage(const FDefinition& Definition, EStage Stage);

/** @brief One activated implementation. The environment owns execution, the
 * host pins the UE registration owner.
 */
struct FModReceiver
{
	/** @brief Pins an owner for the lifetime of a World registration.
	 * @param InOwner Registration owner in the host. An owner without a
	 * live instance ID has no executor or guest callback authority.
	 */
	explicit FModReceiver(UObject* InOwner) : Owner(InOwner)
	{
	}

	/// Host-supplied identity and approved callbacks, valid until Deactivate.
	Env::FInstanceInfo Info;
	/// Actual Blueprint object or an inert host registration owner for WASM.
	TStrongObjectPtr<UObject> Owner;
	/** @brief Per-World aliases and handles. Persistent receivers get fresh
	 * access in each World.
	 */
	TSharedPtr<FModObjectAccess> Access;
	/// Only bindings actually accepted by the game channel, in registration order.
	TArray<Env::FCallbackDesc> Automatic;
};

/** @brief Synchronous invocation state. Nested dispatch restores the
 * suspended outer frame.
 */
struct FModCallFrame
{
	/// Borrowed from the activated scope until Dispatch returns.
	const FModReceiver& Receiver;
	/// Null during GameInstance startup and shutdown.
	FModExtensionWorld* State;
	/// Current channel source. No source is implied by the Mod's input.
	TWeakObjectPtr<UObject> Source;
	/// Exact incoming operation, including the phase that owns a continuation.
	const Env::FCall& Call;
	/** @brief Consumed before entering the downstream chain. Empty outside
	 * wrapping On callbacks.
	 */
	TFunction<bool(TConstArrayView<uint8>, TArray<uint8>&, FString&)> Continue;
	/// Context for borrowed projection tokens, closed before the callback returns.
	uint64 Context = 0;
	/// Current source binding in Context, never an object address.
	uint64 Target = 0;
	/// Pinned by the channel for this delivery only. Null for automatic callbacks.
	const Env::FEventSubscription* Subscription = nullptr;
};

/** @brief One GameInstance/Mod pair. Owns the host, program metadata and
 * environment through the last World.
 */
class FModProgram final : public Env::IModHost
{
public:
	/// Closes partially started programs too. No dispatch may outlive the session.
	~FModProgram() override;

	/** @brief Validate a pinned package against the live game registry before
	 * preparing either executor.
	 * @param Lease Mounted package pinned until Close, even if opening fails.
	 * @param Registry Live game API definitions used to resolve package
	 * imports.
	 * @param Grants Allowed game capabilities. Unset imposes no extra
	 * restriction.
	 * @param Error Reason for admission or executor preparation failure.
	 * @return True when the program is ready to activate scopes.
	 */
	bool Open(TSharedRef<const Loader::FMountedPackage> Lease, API::FRegistry& Registry,
	          const TOptional<TSet<FName>>& Grants, FString& Error);
	/** @brief Create every implementation declared for one scope.
	 * @param Scope Lifetime shared by the new receivers.
	 * @param ScopeId Unique nonzero identity assigned to this activation.
	 * @param Outer GameInstance or World that owns the registration objects.
	 * @param Out Receivers with pinned owners on success, empty on failure.
	 * @param Error Reason for rejecting the activation or a receiver.
	 * @return True on success. Failure unwinds only the new scope.
	 */
	bool Activate(Env::EScope Scope, uint64 ScopeId, UObject& Outer, TArray<FModReceiver>& Out, FString& Error);
	/** @brief Activate the persistent scope once and deliver load notifications.
	 * @param Game GameInstance that owns the persistent registration objects.
	 * @param ScopeId Nonzero identity reserved for the persistent scope.
	 * @param Error Reason for activation or load notification failure.
	 * @return True after all receivers start. On failure the session must call
	 * Close to unwind partial startup.
	 */
	bool Start(UGameInstance& Game, uint64 ScopeId, FString& Error);
	/** @brief Deliver a lifecycle operation if the receiver declares it.
	 * @param Receiver Activated implementation to notify synchronously.
	 * @param State Borrowed World state, null for GameInstance startup and
	 * shutdown.
	 * @param Operation Name of the lifecycle entry to look up.
	 * @param Error Dispatch failure or unexpected lifecycle reply.
	 * @return True if absent or if the callback continues without a value.
	 */
	bool Notify(const FModReceiver& Receiver, FModExtensionWorld* State, const TCHAR* Operation, FString& Error);
	/** @brief Enter one bound implementation and restore the previous frame on
	 * exit.
	 * @param Frame Borrowed receiver and call state for this synchronous
	 * dispatch.
	 * @param Reply Receives the executor response and is cleared on failure.
	 * @param Error Reason the call could not be delivered or completed.
	 * @return True if the environment accepted and completed the call.
	 */
	bool Dispatch(FModCallFrame& Frame, Env::FReply& Reply, FString& Error);
	/** @brief Recheck event authority after projection or nested dispatch.
	 * @param Subscription Original receipt pinned for the current delivery.
	 * @return True while the current World, source and receiver remain live and
	 * the receiver still owns this exact registration.
	 */
	bool IsSubscriptionActive(const Env::FEventSubscription& Subscription) const override;
	/** @brief Resolve a host service or published operation for the active
	 * receiver.
	 * @param InstanceId Identity of the receiver at the top of the dispatch
	 * stack.
	 * @param Call Borrowed operation, signature, stage and encoded input.
	 * @param Reply Receives the result with no output bytes on failure.
	 * @param Error Reason for rejection or failure of the requested operation.
	 * @return True if the service or game operation completed.
	 */
	bool Invoke(uint64 InstanceId, const Env::FCall& Call, Env::FReply& Reply, FString& Error) override;
	/** @brief Consume the current On continuation before entering downstream
	 * code.
	 * @param InstanceId Active wrapping receiver's identity.
	 * @param Call Matching On operation and signature with the forwarded input.
	 * @param Reply Receives downstream bytes on success and is cleared on
	 * failure.
	 * @param Error Reason the continuation expired or downstream execution
	 * failed.
	 * @return True if downstream execution succeeded. A failed downstream call
	 * cannot be replayed.
	 */
	bool Next(uint64 InstanceId, const Env::FCall& Call, Env::FReply& Reply, FString& Error) override;
	/** @brief Revoke a World scope after subscriptions and borrowed handles
	 * drain.
	 * @param ScopeId Identity originally passed to Activate for this World.
	 */
	void StopWorld(uint64 ScopeId);
	/** @brief End persistent callbacks and release the environment before the
	 * package lease.
	 */
	void Close();

	/// Session instances borrowed by individual World plans.
	TArray<FModReceiver> Persistent;

private:
	/// Pinned read-only storage, retained even across a failed activation.
	TSharedPtr<const Loader::FMountedPackage> Package;
	/// Host-approved descriptions, in declaration order.
	TArray<Env::FClassDesc> Classes;
	/// GameInstance scope, zero until activation succeeds.
	uint64 SessionId = 0;
	/// Number of started receivers owed an unload notification during rollback.
	int32 Started = 0;
	/// Borrowed stack top, never supplied by a guest.
	FModCallFrame* Active = nullptr;
	/// Destroyed first so both host and lease remain available throughout Close.
	Env::FEnvironment Environment;
};
} // namespace Mod::Extension
