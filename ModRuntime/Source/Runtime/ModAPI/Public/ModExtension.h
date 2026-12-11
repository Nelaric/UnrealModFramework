// Copyright (c) 2026 Nelaric Contributors
/** @file ModExtension.h
 * @brief Generated Hook and Event contracts and per-World dispatch state.
 * @details Part of the ModAPI module.
 */
#pragma once

#include "ModAPIBlueprint.h"
#include "ModExtensionPayload.h"
#include "Templates/Function.h"
#include "UObject/ObjectKey.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/StrongObjectPtr.h"

#include <type_traits>

class UModInstance;
struct FModExtensionWorld;

/// Contracts for World-scoped Hook, Event, and extension dispatch.
namespace Mod::Extension
{
/// By-value scalar formats shared by generated World contracts.
enum class EScalar : uint8
{
	/// IEEE single precision.
	Float,
	/// IEEE double precision.
	Double,
	/// Signed 32-bit integer.
	Int32,
	/// Signed 64-bit integer.
	Int64,
	/// Boolean.
	Bool,
	/// Unsigned byte.
	Byte,
	/// Reflected value or read-only object projection.
	Projected,
};

/** @brief Gets the fixed format supported for the given UE scalar type.
 * @tparam T Value type carried or operated on by this template.
 * @return Scalar result for scalar type.
 */
template <class T> constexpr EScalar ScalarType()
{
	if constexpr (std::is_same_v<T, float>)
	{
		return EScalar::Float;
	}
	else if constexpr (std::is_same_v<T, double>)
	{
		return EScalar::Double;
	}
	else if constexpr (std::is_same_v<T, int32>)
	{
		return EScalar::Int32;
	}
	else if constexpr (std::is_same_v<T, int64>)
	{
		return EScalar::Int64;
	}
	else if constexpr (std::is_same_v<T, bool>)
	{
		return EScalar::Bool;
	}
	else if constexpr (std::is_same_v<T, FPayload>)
	{
		return EScalar::Projected;
	}
	else
	{
		static_assert(std::is_same_v<T, uint8>, "Unsupported Mod extension scalar type.");
		return EScalar::Byte;
	}
}

/// Declaration kinds used by generated World extensions.
enum class EKind : uint8
{
	/// Surrounds a host operation.
	Hook,
	/// Publishes a gameplay fact.
	Event,
};

/// The synchronous stages at which Mods can participate.
enum class EStage : uint8
{
	/// Before original execution.
	Pre,
	/// After successful execution.
	Post,
	/// A read-only notification.
	Event,
	/// Wraps or replaces the host operation.
	On,
};

/// Operations the host can grant for an individual Hook.
enum class EOperation : uint8
{
	/// Observation only.
	None = 0,
	/// Replaces the next input.
	ModifyInputs = 1 << 0,
	/// Returns a cancellation result.
	Cancel = 1 << 1,
	/// Replaces the returned value.
	ModifyResult = 1 << 2,
	/// Wraps the original operation using a synchronous continuation.
	Wrap = 1 << 3,
	/// Supplies the sole Core replacement.
	Replace = 1 << 4,
};
ENUM_CLASS_FLAGS(EOperation)

/// Stable definition and policy emitted by the export generator.
struct FDefinition
{
	/// Published channel ID.
	FName Id;
	/// Version of the exported declaration.
	FString Version;
	/// Generated signature used to reject incompatible registrations.
	FString Signature;
	/// Published type for a separately projected callback source.
	FName SourceTypeId;
	/// Calling-table signature for the callback source projection.
	FString SourceTypeSignature;
	/// Whether dispatch wraps a host operation or publishes an Event.
	EKind Kind = EKind::Event;
	/// Wire format the handler must support.
	EScalar Scalar = EScalar::Float;
	/// Validation rules for a reflected or packed payload.
	FPayloadType Payload;
	/// Whether Event delivery waits for a World tick.
	bool bQueued = false;
	/// Whether a removed Event listener is skipped in the current dispatch.
	bool bImmediateUnsubscribe = false;
	/// Whether registration may observe or modify inputs before Core.
	bool bPre = false;
	/// Whether registration may observe or modify the completed result.
	bool bPost = false;
	/// Whether registration may wrap or replace Core.
	bool bOn = false;
	/// Operations the host may grant for the declared Hook stages.
	EOperation Operations = EOperation::None;
	/// Grant a Mod needs to subscribe.
	FName Permission;
	/// Grant a Mod needs to publish this Event.
	FName PublishPermission;
	/// Additional grant for replacing the Hook input.
	FName ModifyInputsPermission;
	/// Additional grant for cancelling before Core.
	FName CancelPermission;
	/// Additional grant for replacing the successful result.
	FName ModifyResultPermission;
	/// Whether Mods receive dispatch only on an authoritative World.
	bool bAuthorityOnly = true;
	/// Records the blueprint class selected for the definition.
	FSoftClassPath BlueprintClass;
	/// Records the blueprint core selected for the definition.
	FName BlueprintCore;
	/// Records the blueprint parameter selected for the definition.
	FName BlueprintParameter;
	/// Records the blueprint result selected for the definition.
	FName BlueprintResult;
	/// Records the blueprint result role selected for the definition.
	API::EBlueprintParameter BlueprintResultRole = API::EBlueprintParameter::Output;
	/// The current Hook ID when this definition describes a former name.
	FName DispatchId;
	/// Reflected source class for a native declaration.
	FSoftClassPath NativeSourceClass;
};

/// How to order this registration relative to other participating Mods.
struct FOrder
{
	/// Lower values run first when no explicit edge orders the handlers.
	int32 Priority = 0;
	/// Participating Mod IDs this handler must precede.
	TArray<FString> Before;
	/// Participating Mod IDs that must run before this handler.
	TArray<FString> After;
};

/** @brief Status and complete result of a generated Hook call.
 * @tparam T Value type carried or operated on by this template.
 */
template <class T> struct THookResult
{
	/// Result produced by a successful decision or committed operation.
	T Value{};
	/// Dispatch status, including errors after Core committed.
	API::EError Error = API::EError::None;
	/// Whether a valid Pre decision cancelled Core and supplied a result.
	bool bCancelled = false;
	/// Whether the operation produced effects that may outlive an error.
	bool bCommitted = false;
};

/** @brief Result of the host's original operation.
 * @tparam T Value type carried or operated on by this template.
 */
template <class T> struct TCoreResult
{
	/// Value produced by the operation or its replacement.
	T Value{};
	/// Status from the operation or its replacement.
	API::EError Error = API::EError::None;
	/// Whether Core performed observable effects before returning.
	bool bCommitted = false;
};

/** @brief A handler's decision. Writes and cancellation require the declared
 * grant.
 * @tparam T Value type carried or operated on by this template.
 */
template <class T> struct THookDecision
{
	/// Proposed input, output or cancellation result for the current stage.
	TOptional<T> Value;
	/// A callback error ends Hook processing at this stage.
	API::EError Error = API::EError::None;
	/// Requests Pre cancellation with an authorized complete result.
	bool bCancel = false;
};

/// Float Hook result used by the original extension contract.
using FHookResult = THookResult<float>;
/// Float Core result used by the original extension contract.
using FCoreResult = TCoreResult<float>;
/// Float handler decision used by the original extension contract.
using FHookDecision = THookDecision<float>;

/** @brief A synchronous continuation for a wrapping Hook.
 * @details The wrapper must invoke it exactly once on the Game Thread.
 * Copies also expire when the wrapping callback returns.
 * @tparam T Value type carried or operated on by this template.
 */
template <class T> using TNext = TFunction<TCoreResult<T>(T)>;

/** @brief Typed callbacks stored by a resolved scalar handler.
 * @tparam T Value type carried or operated on by this template.
 * @tparam TContext Context type or value selected by the caller.
 */
template <class T, class... TContext> struct THandlerCalls
{
	/// Records the hook selected for the handler calls.
	TFunction<THookDecision<T>(TContext..., T)> Hook;
	/// Records the event selected for the handler calls.
	TFunction<API::EError(TContext..., T)> Event;
	/// Records the wrap selected for the handler calls.
	TFunction<TCoreResult<T>(TContext..., T, const TNext<T>&)> Wrap;
	/// Records the replace selected for the handler calls.
	TFunction<TCoreResult<T>(TContext..., T)> Replace;
};

/// One resolved handler bound to its original owner and exact signature.
struct FHandler
{
	/// Weak Unreal object reference for the owner in the handler.
	TWeakObjectPtr<UObject> Owner;
	/// Weak Unreal object reference for the target in the handler.
	TWeakObjectPtr<UObject> Target;
	/// Shared identity state used by the handler.
	TSharedPtr<const void> Identity;
	/// Records the function selected for the handler.
	FName Function;
	/// Identifier used by the handler to match the mod.
	FString ModId;
	/// Key used to identify the entry within the current scope.
	FName Key;
	/// Records the order selected for the handler.
	FOrder Order;
	/// Unreal project used as the input scope for the operation.
	TFunction<TModResult<FPayload>(const FPayload&, const TSharedRef<const uint8>&)> Project;
	/// Dispatch stage at which the callback or action applies.
	EStage Stage = EStage::Event;
	/// Records the operations selected for the handler.
	EOperation Operations = EOperation::None;
	/// Records the hook selected for the handler.
	TFunction<FHookDecision(float)> Hook;
	/// Records the event selected for the handler.
	TFunction<API::EError(float)> Event;
	/// Records the serial selected for the handler.
	uint64 Serial = 0;
	/// Records the cancel value selected for the handler.
	float CancelValue = 0;
	/// Restricts an inherited callback to compatible source objects.
	TFunction<bool(const UObject&)> MatchesSource;

public:
	/** @brief Installs callbacks matching the contract's generated scalar type.
	 * @param Calls Calls supplied for the current operation.
	 * @tparam T Value type carried or operated on by this template.
	 */
	template <class T> void SetCalls(THandlerCalls<T> Calls)
	{
		THandlerCalls<T, UObject&> Bound;
		if (Calls.Hook)
		{
			Bound.Hook = [Call = MoveTemp(Calls.Hook)](UObject&, T Value) { return Call(MoveTemp(Value)); };
		}
		if (Calls.Event)
		{
			Bound.Event = [Call = MoveTemp(Calls.Event)](UObject&, T Value) { return Call(MoveTemp(Value)); };
		}
		if (Calls.Wrap)
		{
			Bound.Wrap = [Call = MoveTemp(Calls.Wrap)](UObject&, T Value, const TNext<T>& Next)
			{ return Call(MoveTemp(Value), Next); };
		}
		if (Calls.Replace)
		{
			Bound.Replace = [Call = MoveTemp(Calls.Replace)](UObject&, T Value) { return Call(MoveTemp(Value)); };
		}
		SetSourceCalls(MoveTemp(Bound));
	}

public:
	/** @brief Installs callbacks that receive the source of each dispatch.
	 * @param Calls Calls supplied for the current operation.
	 * @tparam T Value type carried or operated on by this template.
	 */
	template <class T> void SetSourceCalls(THandlerCalls<T, UObject&> Calls)
	{
		Hook = {};
		Event = {};
		Scalar = ScalarType<T>();
		bHasHook = static_cast<bool>(Calls.Hook);
		bHasEvent = static_cast<bool>(Calls.Event);
		bHasWrap = static_cast<bool>(Calls.Wrap);
		bHasReplace = static_cast<bool>(Calls.Replace);
		TypedCalls = MakeShared<THandlerCalls<T, UObject&>>(MoveTemp(Calls));
	}

public:
	/** @brief Whether the selected stage and operation have a callable handler.
	 * @return True when the callback condition holds.
	 */
	bool HasCallback() const
	{
		if (Stage == EStage::On)
		{
			return Operations == EOperation::Wrap ? bHasWrap : Operations == EOperation::Replace && bHasReplace;
		}
		return Stage == EStage::Event ? bHasEvent || Event : bHasHook || Hook;
	}

	/** @brief Handles uses scalar for the handler.
	 * @param Expected Expected supplied for the current operation.
	 * @return True when the handler uses the expected scalar representation.
	 */
	bool UsesScalar(EScalar Expected) const
	{
		return Scalar == Expected;
	}

	/** @brief Borrows the typed callback table for dispatch.
	 * @tparam T Scalar type checked against the channel before dispatch.
	 * @pre UsesScalar(ScalarType<T>()) holds.
	 * @return The typed table, or nullptr for the legacy float callbacks.
	 */
	template <class T> const THandlerCalls<T, UObject&>* GetTypedCalls() const
	{
		return static_cast<const THandlerCalls<T, UObject&>*>(TypedCalls.Get());
	}

private:
	/// Records the scalar selected for the handler.
	EScalar Scalar = EScalar::Float;
	/// Whether hook is available to the handler.
	bool bHasHook = false;
	/// Whether event is available to the handler.
	bool bHasEvent = false;
	/// Whether wrap is available to the handler.
	bool bHasWrap = false;
	/// Whether replace is available to the handler.
	bool bHasReplace = false;
	/// Shared typed calls state used by the handler.
	TSharedPtr<const void> TypedCalls;
};

/// Revocation identity, valid only for the issuing World generation.
struct FSubscription
{
	/// Lookup identity of this entry in the generated API and extension runtime.
	FName Id;
	/// Records the generation selected for the subscription.
	uint64 Generation = 0;
	/// Records the serial selected for the subscription.
	uint64 Serial = 0;
};

/** @brief Orders handlers by dependencies and then stable tie breaks.
 * @param Handlers Registrations in one stage or dependency graph.
 * @param Out Receives indices. Use them only on success.
 * @param Detail Receives the unsatisfied constraints on failure.
 * @return True for a complete order. Cycles prevent publication.
 */
bool SortExtensions(TConstArrayView<FHandler> Handlers, TArray<int32>& Out, FString& Detail);

/** @brief Owns staged and published handlers for one channel.
 * @par Threading
 * Use on the Game Thread. The dispatcher publishes staged edits at an
 * outermost dispatch boundary. Immediate Event removal can skip a
 * listener in the current snapshot.
 */
class FChannel
{
public:
	/** @brief Takes ownership of an immutable generated definition.
	 * @param InDefinition In definition supplied for the current operation.
	 */
	explicit FChannel(FDefinition InDefinition) : Definition(MoveTemp(InDefinition))
	{
	}

	/** @brief Returns the registered definition.
	 * @return Reference to the definition.
	 */
	const FDefinition& GetDefinition() const
	{
		return Definition;
	}

public:
	/** @brief Stages a handler and returns its serial, or rejects a conflict.
	 * @param Handler Handler supplied for the current operation.
	 * @return Result containing the requested value or an API error.
	 */
	TModResult<uint64> Add(FHandler Handler);
	/** @brief Withdraws a serial only from its owner and optional target.
	 * @param Owner Owner whose lifetime or scope governs the operation.
	 * @param Serial Serial supplied for the current operation.
	 * @param Target Target supplied for the current operation.
	 */
	void Remove(UObject& Owner, uint64 Serial, const UObject* Target);
	/** @brief Builds ordered snapshots and reports cycles or competing
	 * replacements.
	 * @param Detail Detail supplied for the current operation.
	 * @return True on success, or false when the operation cannot complete.
	 */
	bool Build(FString& Detail);
	/// Installs the snapshots after all channels build successfully.
	void Publish();
	/// Drops staged edits while preserving immediate Event removals.
	void Discard();
	/** @brief Appends a fingerprint input describing the currently published
	 * order.
	 * @param Out Destination for the sequence of text.
	 */
	void DescribeOrder(TArray<FString>& Out) const;
	/** @brief Checks the handler in the published or staged set, as requested.
	 * @param Owner Owner whose lifetime or scope governs the operation.
	 * @param Serial Serial supplied for the current operation.
	 * @param bPublished Whether to apply the published behavior.
	 * @return True on success, or false when the operation cannot complete.
	 */
	bool Contains(const UModInstance& Owner, uint64 Serial, bool bPublished) const;
	/** @brief Runs Hook handlers and the core operation for one input.
	 * @param Source Source supplied for the current operation.
	 * @param Value Input supplied for the generated API and extension runtime.
	 * @param Core Borrowed callable that performs the underlying operation.
	 * @param ValidateInput Predicate that decides whether an offered input is
	 * admissible.
	 * @param ValidateResult Predicate that checks results offered by extension
	 * handlers.
	 * @tparam T Value type carried or operated on by this template.
	 * @return Hook result with the value or the failure status.
	 */
	template <class T>
	THookResult<T> Invoke(UObject& Source, T Value, TFunctionRef<TCoreResult<T>(T)> Core,
	                      TFunctionRef<bool(T)> ValidateInput, TFunctionRef<bool(T)> ValidateResult);
	/** @brief Delivers to live listeners and logs listener errors without
	 * aborting.
	 * @param Source Source supplied for the current operation.
	 * @param Value Input supplied for the generated API and extension runtime.
	 * @tparam T Value type carried or operated on by this template.
	 * @return API status indicating success or the reported failure.
	 */
	template <class T> API::EError Emit(UObject& Source, T Value);

private:
	/// Type used for snapshot in the generated API and extension runtime.
	using FSnapshot = TArray<TSharedPtr<FHandler>>;
	/// Shared pre state used by the channel.
	TSharedPtr<const FSnapshot> Pre;
	/// Shared post state used by the channel.
	TSharedPtr<const FSnapshot> Post;
	/// Shared on state used by the channel.
	TSharedPtr<const FSnapshot> On;
	/// Shared events state used by the channel.
	TSharedPtr<const FSnapshot> Events;
	/// Shared pending pre state used by the channel.
	TSharedPtr<const FSnapshot> PendingPre;
	/// Shared pending post state used by the channel.
	TSharedPtr<const FSnapshot> PendingPost;
	/// Shared pending on state used by the channel.
	TSharedPtr<const FSnapshot> PendingOn;
	/// Shared pending events state used by the channel.
	TSharedPtr<const FSnapshot> PendingEvents;
	/// Records the desired selected for the channel.
	FSnapshot Desired;
	/// Collection of invoking tracked by the channel.
	TSet<FObjectKey> Invoking;
	/// Records the definition selected for the channel.
	FDefinition Definition;
	/// Records the last serial selected for the channel.
	uint64 LastSerial = 0;
	/// Flag consulted when handling publishing in the channel.
	bool bPublishing = false;
	/// Collection of immediately removed tracked by the channel.
	TSet<uint64> ImmediatelyRemoved;
};

/// A cached link from a host call site to the current World's channel.
struct FEndpoint
{
	/// Weak Unreal object reference for the world in the endpoint.
	TWeakObjectPtr<UWorld> World;
	/// Records the channel selected for the endpoint.
	TWeakPtr<FChannel> Channel;
	/// Current execution state retained by the endpoint.
	TWeakPtr<FModExtensionWorld> State;
	/// Lookup identity of this entry in the generated API and extension runtime.
	FName Id;
};

/// Installs generated definitions in a World before it can become ready.
class MODAPI_API FGeneratedRegistration
{
public:
	/// Appends a generated module's immutable definitions.
	using FDescribe = void (*)(TArray<FDefinition>&);

public:
	/** @brief Initializes a generated registration for the generated API and
	 * extension runtime.
	 * @param InDescribe In describe supplied for the current operation.
	 */
	explicit FGeneratedRegistration(FDescribe InDescribe);
	/// Releases resources owned by the generated registration.
	~FGeneratedRegistration();
	/** @brief Collects definitions from the generated registration entries.
	 * @param Out Destination for the sequence of definition.
	 * @pre Call on the Game Thread.
	 */
	static void DescribeAll(TArray<FDefinition>& Out);

private:
	/// Address of the first accessed through the generated registration.
	static FGeneratedRegistration* First;
	/// Continuation handle offered for the current invocation.
	FGeneratedRegistration* Next;
	/// Records the describe selected for the generated registration.
	FDescribe Describe;
};
} // namespace Mod::Extension
