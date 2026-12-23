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
/** @brief Validate declarations and file layout before UE mounts any Mod
 * content.
 * @param Package Verified archive with unmounted assets.
 * @param Error Receives a diagnostic on rejection.
 * @return True when each required executor accepts its program.
 */
bool AdmitExecutors(const Loader::FMountedPackage& Package, FString& Error);

class FServiceDirectory;
class FModObjectAccess;
class FModAssetAccess;
class FModProgram;

/** @brief Exact SDK callback stage. Lifecycle and unknown values do not
 * identify a game channel.
 * @param Stage Exact stage name emitted by the SDK.
 * @return The game channel stage, or no value for a lifecycle entry.
 */
TOptional<EStage> ChannelStage(const FString& Stage);

/** @brief Shared publication check for admission and subsequent
 * registration.
 * @param Definition Published channel and its supported callback stages.
 * @param Stage Stage requested by the implementation.
 * @return True when this channel admits the requested stage.
 */
bool SupportsStage(const FDefinition& Definition, EStage Stage);

/** @brief One activated implementation. The environment owns execution, the
 * host pins the UE registration owner.
 */
struct FModReceiver
{
	/// Host-supplied identity and approved callbacks, valid until Deactivate.
	Env::FInstanceInfo Info;
	/// Reflected receiver or an inert host-issued owner for a virtual instance.
	TStrongObjectPtr<UObject> Owner;
	/** @brief Per-World aliases and handles. Persistent receivers get fresh
	 * access in each World.
	 */
	TSharedPtr<FModObjectAccess> Access;
	/// Asset handles and requests owned by this activation.
	TSharedPtr<FModAssetAccess> Assets;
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
	/** @brief Lifetime of game object views reissued specifically for this
	 * synchronous invocation.
	 */
	TSharedPtr<const uint8> BorrowLifetime;
	/// Set only by the service directory after checking the exact endpoints.
	bool bServiceDelivery = false;
	/// Set only on completion of a host-issued asset ticket.
	bool bAssetDelivery = false;
	/** @brief Project a script asset as a read-only World payload.
	 * @param Asset Receiver-owned object supplied to a typed operation.
	 * @param Type Published object type of the destination.
	 * @return A borrow that expires with this frame, or zero on mismatch.
	 */
	uint64 BorrowAsset(UObject& Asset, FName Type);
	/** @brief Release any transient native context after all returned tokens
	 * have been projected.
	 */
	~FModCallFrame();
};

/** @brief One GameInstance/Mod pair. Owns the host, program metadata and
 * environment through the last World.
 */
class FModProgram final : public Env::IModHost, public TSharedFromThis<FModProgram>
{
public:
	/// Closes partially started programs too. No dispatch may outlive the session.
	~FModProgram() override;

	/** @brief Validate the pinned package against the live registry before
	 * preparing either executor.
	 * @param Lease Package reference retained for the program's lifetime.
	 * @param Registry Game registry defining available operations and callers.
	 * @param Grants Optional host restrictions on package permissions.
	 * @param Error Receives a diagnostic if the operation fails.
	 * @return True if admission and executor preparation both succeed.
	 */
	bool Open(TSharedRef<const Loader::FMountedPackage> Lease, API::FRegistry& Registry,
	          const TOptional<TSet<FName>>& Grants, FString& Error);
	/** @brief Create all implementations for one scope. Failure unwinds the new
	 * scope and leaves Out empty.
	 * @param Scope Lifetime shared by all newly created receivers.
	 * @param ScopeId Host identity of the specific GameInstance or World.
	 * @param Outer Engine object that owns the activated receivers.
	 * @param Out Receives the complete list of activated receivers.
	 * @param Error Receives a diagnostic if the operation fails.
	 * @return True if every implementation in this scope was created.
	 */
	bool Activate(Env::EScope Scope, uint64 ScopeId, UObject& Outer, TArray<FModReceiver>& Out, FString& Error);
	/** @brief Start the persistent scope once. Rollback belongs to the session.
	 * @param Game Game instance that owns the persistent receivers.
	 * @param ScopeId Persistent scope identity assigned by the host.
	 * @param Error Receives a diagnostic if the operation fails.
	 * @return True if activation and startup callbacks completed.
	 */
	bool Start(UGameInstance& Game, uint64 ScopeId, FString& Error);
	/** @brief Deliver a declared lifecycle entry. Absence of an override
	 * requires no callback.
	 * @param Receiver Implementation receiving the lifecycle notification.
	 * @param State World context, or null for a persistent callback.
	 * @param Operation Name of the lifecycle operation to deliver.
	 * @param Error Receives a diagnostic if the operation fails.
	 * @return True if no override was present or delivery succeeded.
	 */
	bool Notify(const FModReceiver& Receiver, FModExtensionWorld* State, const TCHAR* Operation, FString& Error);
	/** @brief Enter one bound implementation. Failure clears Reply and restores
	 * the previous frame.
	 * @param Frame Bound receiver, operation and borrowed arguments.
	 * @param Reply Receives the implementation's action and projected output.
	 * @param Error Receives a diagnostic if the operation fails.
	 * @return True after a successful synchronous dispatch.
	 */
	bool Dispatch(FModCallFrame& Frame, Env::FReply& Reply, FString& Error);
	/** @brief Confirm that the current World and receiver still own this exact
	 * channel registration.
	 * @param Subscription Registration selected before event projection.
	 * @return True if this exact receiver registration is still live.
	 */
	bool IsSubscriptionActive(const Env::FEventSubscription& Subscription) const override;
	/** @brief Resolve only a registered game operation for the active receiver.
	 * Failure returns no bytes.
	 * @param InstanceId Identity of the receiver issuing the request.
	 * @param Call Published operation and its projected arguments.
	 * @param Reply Receives the encoded result on success.
	 * @param Error Receives a diagnostic if the operation fails.
	 * @return True if the active receiver was allowed to complete the call.
	 */
	bool Invoke(uint64 InstanceId, const Env::FCall& Call, Env::FReply& Reply, FString& Error) override;
	/** @brief Consume the exact active On continuation once. A failed downstream
	 * call is never replayed.
	 * @param InstanceId Receiver currently wrapping the operation.
	 * @param Call Original operation identity and continuation input.
	 * @param Reply Receives the downstream action and result.
	 * @param Error Receives a diagnostic if the operation fails.
	 * @return True when the matching continuation completed successfully.
	 */
	bool Next(uint64 InstanceId, const Env::FCall& Call, Env::FReply& Reply, FString& Error) override;
	/** @brief Revoke this World after its subscriptions and borrowed handles
	 * have drained.
	 * @param ScopeId World activation to retire without closing other scopes.
	 */
	void StopWorld(uint64 ScopeId);
	/** @brief End persistent callbacks and release the environment before the
	 * package lease.
	 */
	void Close();

	/// @copydoc Env::IModHost::IsServiceDelivery
	bool IsServiceDelivery(uint64 InstanceId, const Env::FCall& Call) const override
	{
		return Active && &Active->Call == &Call && Active->Receiver.Info.InstanceId == InstanceId &&
		       Active->bServiceDelivery;
	}

	/// @copydoc Env::IModHost::IsAssetDelivery
	bool IsAssetDelivery(uint64 InstanceId, const Env::FCall& Call) const override
	{
		return Active && &Active->Call == &Call && Active->Receiver.Info.InstanceId == InstanceId &&
		       Active->bAssetDelivery;
	}

	/** @brief Fire load notifications only after the session has registered all
	 * persistent services.
	 * @param Error Receives a diagnostic on failure.
	 * @return True if all persistent startup callbacks succeeded.
	 */
	bool NotifyStarted(FString& Error);

	/// Weak to avoid extending the lifetime of a draining session.
	TWeakPtr<FServiceDirectory> Directory;

	/// Session instances borrowed by individual World plans.
	TArray<FModReceiver> Persistent;

private:
	/// Pinned read-only storage, retained even across a failed activation.
	TSharedPtr<const Loader::FMountedPackage> Package;
	/// File-level asset references shared across Worlds of this GameInstance.
	TSharedPtr<FModAssetAccess> SharedAssets;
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
