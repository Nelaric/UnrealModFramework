// Copyright (c) 2026 Nelaric Contributors
/** @file ModEnv.h
 * @brief Defines the host, executor and instance contracts of ModEnv.
 * @details Game Thread only. Program and call views are borrowed for the
 * duration of the receiving call. All payloads use the published
 * signature's value and handle projections. Host addresses and object
 * layouts are invalid.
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
 * or World shutdown. A running delivery pins its own copy of the reference
 * through reentry. No part of the record is encoded into guest memory.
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
	 * @param Subscription Host registration retained during event projection.
	 * @return True if this exact registration is still valid for delivery.
	 */
	virtual bool IsSubscriptionActive(const FEventSubscription& Subscription) const
	{
		return false;
	}

	/** @brief Invoke an operation bound to InstanceId in the current frame.
	 * @param InstanceId Active receiver requesting the host operation.
	 * @param Call Approved operation identity and projected arguments.
	 * @param Reply Receives only the authorized operation's output.
	 * @param OutError Receives a diagnostic if the operation fails.
	 * @return False for unbound, unauthorized or invalid calls, with no output.
	 */
	virtual bool Invoke(uint64 InstanceId, const FCall& Call, FReply& Reply, FString& OutError) = 0;

	/** @brief Continue the host's current On chain for InstanceId.
	 * @param InstanceId Receiver currently executing the wrapping callback.
	 * @param Call Operation and arguments of the active continuation.
	 * @param Reply Receives the result produced by the downstream chain.
	 * @param OutError Receives a diagnostic if the operation fails.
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
	 * @param Call Game operation and projected input for this receiver.
	 * @param Reply Receives the host response within the shared frame budget.
	 * @param OutError Receives a diagnostic if the operation fails.
	 * @return False for an inactive frame, exhausted budget or host rejection.
	 */
	virtual bool Invoke(const FCall& Call, FReply& Reply, FString& OutError) = 0;

	/** @brief Continue the same operation, signature and On stage once.
	 * @param Call Matching On operation with the continuation payload.
	 * @param Reply Receives the result from the remaining callback chain.
	 * @param OutError Receives a diagnostic if the operation fails.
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
	 * @param Call Bound operation and input for this implementation.
	 * @param Context Borrowed access to the host until the callback returns.
	 * @param Reply Receives the callback's action and encoded return value.
	 * @param OutError Receives a diagnostic if the operation fails.
	 * @return False with an empty reply and a diagnostic on execution failure.
	 */
	virtual bool Dispatch(const FCall& Call, IModCallContext& Context, FReply& Reply, FString& OutError) = 0;

	/** @brief Deliver one manual event without invoking an automatic override.
	 * @pre ModEnv has admitted the receiver and pinned the exact registration.
	 * @param Subscription Host-owned receipt borrowed until return.
	 * @param Call Projected event input and identity of the bound channel.
	 * @param Context Access restricted to this synchronous delivery.
	 * @param Reply Receives the delivery result, or nothing on rejection.
	 * @param OutError Receives a diagnostic if the operation fails.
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
	 * @details Program covers both kinds. Copy any data retained after return.
	 * @param Program Admitted package entries and approved callback
	 * descriptors.
	 * @param OutError Receives a diagnostic if the operation fails.
	 * @return False on a mismatch. Close must support partially prepared state.
	 */
	virtual bool Prepare(const FProgramView& Program, FString& OutError) = 0;

	/** @brief Copy only the scheduling request for an approved binding after
	 * Prepare.
	 * @param ClassId Published identity of the prepared class.
	 * @param Callback Approved callback whose order is being queried.
	 * @param Out Receives priority and relative scheduling constraints.
	 * @return False on a binding mismatch. Backends without ordering use the
	 * defaults.
	 */
	virtual bool GetCallbackOrder(const FString& ClassId, const FCallbackDesc& Callback, FCallbackOrder& Out) const
	{
		Out = {};
		return true;
	}

	/** @brief Allocate one instance for the approved Class and InstanceId.
	 * @details Class is borrowed. Initialization needing game access must use a
	 * bound Dispatch after activation.
	 * @param Class Prepared class descriptor for the new implementation.
	 * @param InstanceId Environment-issued identity of the new receiver.
	 * @param Out Receives exclusive ownership of the created instance.
	 * @param OutError Receives a diagnostic if the operation fails.
	 * @return True transfers a non-null instance to Out. Failure leaves it
	 * null.
	 */
	virtual bool Create(const FClassDesc& Class, uint64 InstanceId, TUniquePtr<IModInstance>& Out,
	                    FString& OutError) = 0;

	/** @brief Release backend resources after all instances, including on
	 * Prepare failure.
	 */
	virtual void Close() = 0;
};

/** @brief Install a factory during module startup on the Game Thread.
 * @details Each invocation transfers a fresh executor to one environment.
 * Only the successful registrant owns the corresponding unregister
 * operation.
 * @param Kind Backend identity reserved by this registration.
 * @param Factory Creates a fresh executor for each environment.
 * @return False for invalid or duplicate registration. The original stays
 * installed.
 */
MODENV_API bool RegisterExecutor(EExecutorKind Kind, TFunction<TUniquePtr<IModExecutor>()> Factory);

/** @brief Remove the registering module's factory before unloading its code.
 * @pre The owner must keep its module loaded through the last lease.
 * Removal while in use logs an error and leaves the registration intact.
 * The owner must retry after draining every environment that uses this
 * backend.
 * @param Kind Backend identity owned by the unloading module.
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
	/// Prevent shared ownership of the executor and its scopes.
	FEnvironment(const FEnvironment&) = delete;
	FEnvironment& operator=(const FEnvironment&) = delete;

	/** @brief Freeze approved class descriptors and prepare only required
	 * executors.
	 * @pre Host has reconciled SDK parents, signatures and permissions with the
	 * package.
	 * @param Host Game-side callbacks that remain available until close.
	 * @param Program Approved package view borrowed during preparation.
	 * @param OutError Receives a diagnostic if the operation fails.
	 * @return False on invalid state or preparation failure. A failed new
	 * opening releases acquired resources in reverse order.
	 */
	bool Open(const FProgramView& Program, IModHost& Host, FString& OutError);

	/** @brief Create one instance per matching class for a host scope.
	 * @details Activate outside dispatch. One GameInstance and multiple
	 * distinct World IDs can coexist. Even an empty activation reserves its
	 * scope.
	 * @param Scope Lifetime category of the receivers to create.
	 * @param ScopeId Unique host identifier within that lifetime.
	 * @param Out Receives snapshots of every instance created in this scope.
	 * @param OutError Receives a diagnostic if the operation fails.
	 * @return False with an empty Out on duplicate activation or failure.
	 * Existing scopes are preserved. Out owns its snapshots on success.
	 */
	bool Activate(EScope Scope, uint64 ScopeId, TArray<FInstanceInfo>& Out, FString& OutError);

	/** @brief Deliver an exact approved callback to an active instance.
	 * @pre For a manual event the host supplies the live registration from the
	 * emitting World and pins it until return. Other calls pass null.
	 * @validation Checks the instance, World scope, event identity and token
	 * separately from the frozen automatic callback table.
	 * @details A synchronous tree shares 32 levels, 1024 dispatches, 1024 host
	 * requests and 16 MiB of identifiers, input and successful output. Each
	 * environment also admits up to 4096 requests and 64 MiB per engine frame.
	 * The host bounds the lifetime and size of its pending event queue.
	 * @param InstanceId Active implementation that owns the requested binding.
	 * @param Call Operation, stage, signature and borrowed callback input.
	 * @param Reply Receives the resulting action and encoded output.
	 * @param Subscription Live receipt for manual delivery, otherwise null.
	 * @param OutError Receives a diagnostic if the operation fails.
	 * @return False with empty output for a stale identity, invalid binding,
	 * resource limit, backend error or retirement during the call. No
	 * downstream operation is replayed.
	 */
	bool Dispatch(uint64 InstanceId, const FCall& Call, FReply& Reply, FString& OutError,
	              const FEventSubscription* Subscription = nullptr);

	/** @brief Retire only the matching scope in reverse creation order. Missing
	 * scopes are ignored.
	 * @param Scope Lifetime category of the instances to retire.
	 * @param ScopeId Host identifier of the activation to close.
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
