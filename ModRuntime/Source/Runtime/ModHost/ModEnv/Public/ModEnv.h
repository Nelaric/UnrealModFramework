// Copyright (c) 2026 Nelaric Contributors
/** @file ModEnv.h
 * @brief Defines the host, executor and instance contracts of ModEnv.
 * @details Game Thread only. Program and call views are borrowed for the
 * duration of the receiving call. All payloads use the published signature's
 * value and handle projections. Host addresses and object layouts are
 * invalid.
 */
#pragma once

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

/** @brief One environment binds a Mod to one GameInstance host.
 * @details Fallible operations return false with a diagnostic in OutError
 * and no committable output. Success clears OutError. Input storage must
 * remain valid and separate from output storage throughout each call.
 */
namespace Mod::Env
{
/// Selects a factory installed by the game.
enum class EExecutorKind : uint8
{
	/// Generated C++ SDK program.
	Wasm,
	/// Cooked SDK behavior class.
	Blueprint
};

/// Determines the lifetime of an automatic instance.
enum class EScope : uint8
{
	/// Persistent for the game session.
	GameInstance,
	/// Independent for each active World.
	World
};

/** @brief Scheduling request for one automatic callback. The host orders all
 * participating Mods.
 */
struct MODENV_API FCallbackOrder
{
	/// Lower values run first when unconstrained.
	int32 Priority = 0;
	/// Participating Mod IDs this callback precedes.
	TArray<FString> Before;
	/// Participating Mod IDs that precede this callback.
	TArray<FString> After;
};

/// One exact incoming binding, approved by the host before Open.
struct MODENV_API FCallbackDesc
{
	/// Published callback channel.
	FString OperationId;
	/// Published value and handle projection.
	FString SignatureId;
	/// Dispatch phase, including On for a wrapping hook.
	FString Stage;
	/// Filled after Prepare. Excluded from binding identity and authorization.
	FCallbackOrder Order{};
};

/// One concrete direct implementation of an approved SDK type.
struct MODENV_API FClassDesc
{
	/// Stable identity unique within this Mod across both executors.
	FString ClassId;
	/// Direct SDK parent, shared by any number of implementations.
	FString ParentTypeId;
	/// Backend creation entry or generated Blueprint class path.
	FString Entry;
	/// Executor that must resolve Entry.
	EExecutorKind Kind = EExecutorKind::Wasm;
	/// Lifetime selected by the published contract.
	EScope Scope = EScope::World;
	/// Incoming bindings only. The host owns outbound API authorization.
	TArray<FCallbackDesc> Callbacks;
};

/// Program supplied by the host, with arrays borrowed until return.
struct MODENV_API FProgramView
{
	/// Package identity fixed by the host.
	FString ModId;
	/// All approved implementations in declaration order.
	TConstArrayView<FClassDesc> Classes;
	/// Standard WASM bytes, empty for a program without WASM.
	TConstArrayView<uint8> WasmCode;
};

/** @brief Event request decoded by an executor. No guest addresses or guest
 * buffers cross this boundary.
 */
struct MODENV_API FEventRequest
{
	/// Backend token local to one receiver.
	uint32 DelegateId = 0;
	/// Published event name and signature, empty for removal.
	FString OperationId;
	/// Exact signature of the requested event.
	FString SignatureId;
	/// Projected input width in bytes.
	uint32 Width = 0;
};

/// A synchronous call with a borrowed, signature-encoded payload.
struct MODENV_API FCall
{
	/// Target operation in the active binding.
	FString OperationId;
	/// Identifies the projection used for both input and output.
	FString SignatureId;
	/// Nonempty phase token. Only the exact token On permits a continuation.
	FString Stage;
	/// Projected input bytes valid through the call.
	TConstArrayView<uint8> Input;
	/// Decoded event data borrowed for Subscribe and Unsubscribe only.
	const FEventRequest* Event = nullptr;
};

/** @brief Host authority for one accepted World event registration.
 * @details The receiver owns this record until withdrawal, snapshot discard
 * or World shutdown.
 * A running delivery pins its own copy of the reference through reentry.
 * No part of the record is encoded into guest memory.
 */
struct MODENV_API FEventSubscription
{
	/// Fixed receiver, including for a GameInstance listening in multiple Worlds.
	uint64 InstanceId = 0;
	/// Active World scope that issued the channel serial.
	uint64 WorldId = 0;
	/// Nonzero serial unique within the registered channel.
	uint64 Serial = 0;
	/// Exact published identity and backend-specific delivery stage.
	FCallbackDesc Callback;
	/// WASM guest token, zero for Blueprint subscriptions.
	uint32 DelegateId = 0;
	/// Blueprint delegate validated by the host. Empty for WASM.
	TFunction<bool()> Deliver;
};

/// Backend-independent effect requested by a completed callback.
enum class ECallbackAction : uint8
{
	/// Keep the current result.
	Continue,
	/// Replace the projected value.
	Replace,
	/// Cancel the operation with the projected result.
	Cancel
};

/// Owns the result of a successful call.
struct MODENV_API FReply
{
	/// Projected output bytes, empty on failure.
	TArray<uint8> Output;
	/** @brief Host-only receipt for Subscribe. Retaining this weak reference
	 * keeps no registration alive.
	 */
	TWeakPtr<const FEventSubscription> Subscription;
	/// The projected output never contains an executor's action byte.
	ECallbackAction Action = ECallbackAction::Continue;
};

/// Owning snapshot returned after the whole scope activates.
struct MODENV_API FInstanceInfo
{
	/// Host-generated identity, revoked on scope deactivation.
	uint64 InstanceId = 0;
	/// Copy of the approved class and its callback bindings.
	FClassDesc Class;
};

/** @brief Game-side authority for one environment, borrowed through shutdown.
 * @details The host resolves the source and permissions using the current
 * registration and the supplied instance. It owns signature decoding,
 * object validation, event ordering and any committed downstream result.
 */
class MODENV_API IModHost
{
public:
	/// Destroy only after the last environment call has unwound.
	virtual ~IModHost() = default;

	/** @brief Confirm the exact receipt against the host's live channel and
	 * receiver.
	 * @details Called at delivery after input projection. Hosts that do not
	 * support dynamic subscriptions admit only declared callbacks.
	 * @param Subscription Host-issued registration pinned for this delivery.
	 * @return True only if the original binding is still active. The default
	 * rejects every manual subscription.
	 */
	virtual bool IsSubscriptionActive(const FEventSubscription& Subscription) const
	{
		return false;
	}

	/** @brief Invoke an operation bound to InstanceId in the current frame.
	 * @param InstanceId Active receiver whose permissions govern the operation.
	 * @param Call Borrowed operation identity and projected arguments.
	 * @param Reply Receives the operation result or an empty reply on failure.
	 * @param OutError Reason for rejection or execution failure.
	 * @return False for unbound, unauthorized or invalid calls.
	 */
	virtual bool Invoke(uint64 InstanceId, const FCall& Call, FReply& Reply, FString& OutError) = 0;

	/** @brief Continue the host's current On chain for InstanceId.
	 * @param InstanceId Receiver that owns the active wrapping hook.
	 * @param Call Matching operation and signature with the forwarded input.
	 * @param Reply Receives the downstream result or an empty reply on failure.
	 * @param OutError Reason the chain could not be entered or completed.
	 * @return False on failure. Downstream effects may already be committed.
	 */
	virtual bool Next(uint64 InstanceId, const FCall& Call, FReply& Reply, FString& OutError) = 0;
};

/** @brief Borrowed only by the current Dispatch. Never retain or expose it
 * to a Mod. Nested callbacks suspend this context until they return.
 */
class MODENV_API IModCallContext
{
public:
	/// The environment owns the context and ends it at callback return.
	virtual ~IModCallContext() = default;

	/** @brief Request a projected game operation for the fixed caller.
	 * @details The environment validates frame lifetime and identity fields.
	 * IModHost resolves the operation against its actual outbound bindings.
	 * @param Call Borrowed request identifying the operation and projected
	 * input.
	 * @param Reply Receives the host response, empty on failure.
	 * @param OutError Diagnostic from admission or the host operation.
	 * @return False for an inactive frame, exhausted budget or host rejection.
	 */
	virtual bool Invoke(const FCall& Call, FReply& Reply, FString& OutError) = 0;

	/** @brief Continue the same operation, signature and On stage once.
	 * @param Call Matching On request with the input for the downstream chain.
	 * @param Reply Receives downstream output on success, empty on failure.
	 * @param OutError Reason the request was rejected or downstream execution
	 * failed.
	 * @return False for mismatched or repeated requests. Entering the host
	 * consumes the continuation even if the downstream call fails.
	 */
	virtual bool Next(const FCall& Call, FReply& Reply, FString& OutError) = 0;
};

/// One concrete implementation owned exclusively by its active scope.
class MODENV_API IModInstance
{
public:
	/// Destruction follows Close, including activation rollback.
	virtual ~IModInstance() = default;

	/** @brief Run a bound callback using the supplied frame for game access.
	 * @param Call Approved callback identity and borrowed projected input.
	 * @param Context Game access borrowed only for the current dispatch.
	 * @param Reply Receives the callback action and any projected result.
	 * @param OutError Diagnostic from callback resolution or execution.
	 * @return False with an empty reply on execution failure.
	 */
	virtual bool Dispatch(const FCall& Call, IModCallContext& Context, FReply& Reply, FString& OutError) = 0;

	/** @brief Deliver one manual event without invoking an automatic override.
	 * @pre ModEnv has admitted the receiver and pinned the exact registration.
	 * @param Call Event identity and projected input borrowed for delivery.
	 * @param Context Game access limited to the current event frame.
	 * @param Subscription Host-owned receipt borrowed until return.
	 * @param Reply Receives the result of invoking the registered delegate.
	 * @param OutError Reason delivery failed or is unsupported by this
	 * executor.
	 * @return False with an empty reply for an unsupported or invalid delivery.
	 */
	virtual bool DispatchSubscription(const FCall& Call, IModCallContext& Context,
	                                  const FEventSubscription& Subscription, FReply& Reply, FString& OutError)
	{
		Reply = {};
		OutError = TEXT("This Mod executor cannot deliver subscriptions.");
		return false;
	}

	/// Release instance state after calls have drained. No game calls are allowed.
	virtual void Close() = 0;
};

/// Private to one environment. Prepare and Create have no game access.
class MODENV_API IModExecutor
{
public:
	/// Destruction precedes release of the factory lease.
	virtual ~IModExecutor() = default;

	/// Return the fixed backend identity used to validate the factory result.
	virtual EExecutorKind GetKind() const = 0;

	/** @brief Verify actual entries, dependencies and callbacks for this kind.
	 * @param Program Borrowed declarations for both kinds and any WASM code.
	 * Copy any data retained after return.
	 * @param OutError Reason validation or backend initialization failed.
	 * @return False on a mismatch. Close must support partially prepared state.
	 */
	virtual bool Prepare(const FProgramView& Program, FString& OutError) = 0;

	/** @brief Copy only the scheduling request for an approved binding after
	 * Prepare.
	 * @param ClassId Stable identity of the prepared implementation.
	 * @param Callback Approved operation, signature and phase to look up.
	 * @param Out Receives the scheduling request or defaults for an executor
	 * without ordering.
	 * @return False on a binding mismatch.
	 */
	virtual bool GetCallbackOrder(const FString& ClassId, const FCallbackDesc& Callback, FCallbackOrder& Out) const
	{
		Out = {};
		return true;
	}

	/** @brief Allocate one instance for an approved implementation.
	 * @details Initialization needing game access must use a bound Dispatch
	 * after activation.
	 * @param Class Borrowed class declaration verified during Prepare.
	 * @param InstanceId Environment-assigned identity for this instance.
	 * @param Out Receives exclusive ownership of the new instance on success.
	 * @param OutError Reason the executor could not create the instance.
	 * @return True transfers a non-null instance to Out. Failure leaves it
	 * null.
	 */
	virtual bool Create(const FClassDesc& Class, uint64 InstanceId, TUniquePtr<IModInstance>& Out,
	                    FString& OutError) = 0;

	/** @brief Release backend resources after all instances, including on Prepare
	 * failure.
	 */
	virtual void Close() = 0;
};

/** @brief Install a factory during module startup on the Game Thread.
 * @details Only the successful registrant owns the corresponding unregister
 * operation.
 * @param Kind Backend slot supplied by the registering module.
 * @param Factory Callable stored on success. Each invocation transfers a
 * fresh executor to one environment.
 * @return False for invalid or duplicate registration. The original stays
 * installed.
 */
MODENV_API bool RegisterExecutor(EExecutorKind Kind, TFunction<TUniquePtr<IModExecutor>()> Factory);

/** @brief Remove the registering module's factory before unloading its code.
 * @pre The owner must keep its module loaded through the last lease.
 * Removal while in use logs an error and leaves the registration intact.
 * The owner must retry after draining every environment that uses this
 * backend.
 * @param Kind Backend slot previously installed by this module.
 */
MODENV_API void UnregisterExecutor(EExecutorKind Kind);

/** @brief Game Thread owner of one Mod's executors and scoped instances.
 * @details Close and Deactivate revoke access immediately. Reentrant requests
 * defer destruction until executing backend code has returned. The host and
 * package must remain alive through the outermost call, including teardown.
 */
class MODENV_API FEnvironment final
{
public:
	/// Construct a closed environment with no borrowed host.
	FEnvironment();
	/// Request Close before releasing ownership of the environment.
	~FEnvironment();
	/// An environment has unique ownership of its program instances.
	FEnvironment(const FEnvironment&) = delete;
	/** @brief Prevent reassignment of uniquely owned program instances.
	 * @return No reference can be obtained because assignment is deleted.
	 */
	FEnvironment& operator=(const FEnvironment&) = delete;

	/** @brief Freeze approved class descriptors and prepare only required
	 * executors.
	 * @pre Host has reconciled SDK parents, signatures and permissions with the
	 * package.
	 * @param Program Approved declarations and bytecode borrowed until return.
	 * @param Host Game authority borrowed through shutdown and the outermost
	 * call.
	 * @param OutError Diagnostic from state validation or executor preparation.
	 * @return False on invalid state or preparation failure. A failed new
	 * opening releases acquired resources in reverse order.
	 */
	bool Open(const FProgramView& Program, IModHost& Host, FString& OutError);

	/** @brief Create one instance per matching class for a host scope.
	 * @details Activate outside dispatch. One GameInstance and multiple
	 * distinct World IDs can coexist. Even an empty activation reserves its
	 * scope.
	 * @param Scope Lifetime of the classes to instantiate.
	 * @param ScopeId Host identity used to retire this activation.
	 * @param Out Owns the instance snapshots on success, empty on failure.
	 * @param OutError Reason for rejecting the scope or failing instance
	 * creation.
	 * @return False on duplicate activation or failure. Existing scopes are
	 * preserved.
	 */
	bool Activate(EScope Scope, uint64 ScopeId, TArray<FInstanceInfo>& Out, FString& OutError);

	/** @brief Deliver an exact approved callback to an active instance.
	 * @pre For a manual event the host pins the live registration from the
	 * emitting World until return.
	 * @validation Checks the instance, World scope, event identity and token
	 * separately from the frozen automatic callback table.
	 * @details A synchronous tree shares 32 levels, 1024 dispatches, 1024 host
	 * requests and 16 MiB of identifiers, input and successful output. Each
	 * environment also admits up to 4096 requests and 64 MiB per engine frame.
	 * The host bounds the lifetime and size of its pending event queue.
	 * @param InstanceId Identity returned by the owning scope's activation.
	 * @param Call Borrowed operation, signature, stage and projected input.
	 * @param Reply Receives the callback action and owned output on success.
	 * @param OutError Diagnostic from admission, execution or scope retirement.
	 * @param Subscription Pinned receipt for a manual event, null for a
	 * declared callback.
	 * @return False with empty output for a stale identity, invalid binding,
	 * resource limit, backend error or retirement during the call. No
	 * downstream operation is replayed.
	 */
	bool Dispatch(uint64 InstanceId, const FCall& Call, FReply& Reply, FString& OutError,
	              const FEventSubscription* Subscription = nullptr);

	/** @brief Retire only the matching scope in reverse creation order. Missing
	 * scopes are ignored.
	 * @param Scope Lifetime originally selected for activation.
	 * @param ScopeId Host identity supplied when activating that scope.
	 */
	void Deactivate(EScope Scope, uint64 ScopeId);

	/// Idempotently retire all scopes and then release executors in reverse order.
	void Close();

private:
	/// An in-flight call pins its state through reentrant shutdown.
	struct FState;
	TSharedPtr<FState> State;
};
} // namespace Mod::Env
