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

/// Per-package host bindings. Instance IDs are local to their owning environment.
namespace Mod::Extension
{
class FModObjectAccess;
class FModProgram;

/// Exact SDK callback stage. Lifecycle and unknown values do not identify a game channel.
TOptional<EStage> ChannelStage(const FString& Stage);

/// Shared publication check for admission and subsequent registration.
bool SupportsStage(const FDefinition& Definition, EStage Stage);

/// One activated implementation. The environment owns execution, the host pins the UE registration owner.
struct FModReceiver
{
	/// Host-supplied identity and approved callbacks, valid until Deactivate.
	Env::FInstanceInfo Info;
	/// Actual Blueprint object or an inert host registration owner for WASM.
	TStrongObjectPtr<UObject> Owner;
	/// Per-World aliases and handles. Persistent receivers get fresh access in each World.
	TSharedPtr<FModObjectAccess> Access;
	/// Only bindings actually accepted by the game channel, in registration order.
	TArray<Env::FCallbackDesc> Automatic;
};

/// Synchronous invocation state. Nested dispatch restores the suspended outer frame.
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
	/// Consumed before entering the downstream chain. Empty outside wrapping On callbacks.
	TFunction<bool(TConstArrayView<uint8>, TArray<uint8>&, FString&)> Continue;
	/// Context for borrowed projection tokens, closed before the callback returns.
	uint64 Context = 0;
	/// Current source binding in Context, never an object address.
	uint64 Target = 0;
	/// Pinned by the channel for this delivery only. Null for automatic callbacks.
	const Env::FEventSubscription* Subscription = nullptr;
};

/// One GameInstance/Mod pair. Owns the host, program metadata and environment through the last World.
class FModProgram final : public Env::IModHost
{
public:
	/// Closes partially started programs too. No dispatch may outlive the session.
	~FModProgram() override;

	/// Validate the pinned package against the live registry before preparing either executor.
	bool Open(TSharedRef<const Loader::FMountedPackage> Lease, API::FRegistry& Registry,
	          const TOptional<TSet<FName>>& Grants, FString& Error);
	/// Create all implementations for one scope. Failure unwinds the new scope and leaves Out empty.
	bool Activate(Env::EScope Scope, uint64 ScopeId, UObject& Outer, TArray<FModReceiver>& Out, FString& Error);
	/// Start the persistent scope once. Rollback belongs to the session.
	bool Start(UGameInstance& Game, uint64 ScopeId, FString& Error);
	/// Deliver a declared lifecycle entry. Absence of an override requires no callback.
	bool Notify(const FModReceiver& Receiver, FModExtensionWorld* State, const TCHAR* Operation, FString& Error);
	/// Enter one bound implementation. Failure clears Reply and restores the previous frame.
	bool Dispatch(FModCallFrame& Frame, Env::FReply& Reply, FString& Error);
	/// Confirm that the current World and receiver still own this exact channel registration.
	bool IsSubscriptionActive(const Env::FEventSubscription& Subscription) const override;
	/// Resolve only a registered game operation for the active receiver. Failure returns no bytes.
	bool Invoke(uint64 InstanceId, const Env::FCall& Call, Env::FReply& Reply, FString& Error) override;
	/// Consume the exact active On continuation once. A failed downstream call is never replayed.
	bool Next(uint64 InstanceId, const Env::FCall& Call, Env::FReply& Reply, FString& Error) override;
	/// Revoke this World after its subscriptions and borrowed handles have drained.
	void StopWorld(uint64 ScopeId);
	/// End persistent callbacks and release the environment before the package lease.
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
