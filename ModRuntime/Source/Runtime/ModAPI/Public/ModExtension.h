// Copyright (c) 2026 Nelaric Contributors
/** @file ModExtension.h
 * @brief Generated Hook and Event contracts and per-World dispatch state.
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

/// Gets the fixed format supported for the given UE scalar type.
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
	FSoftClassPath BlueprintClass;
	FName BlueprintCore;
	FName BlueprintParameter;
	FName BlueprintResult;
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

/// Status and complete result of a generated Hook call.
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

/// Result of the host's original operation.
template <class T> struct TCoreResult
{
	/// Value produced by the operation or its replacement.
	T Value{};
	/// Status from the operation or its replacement.
	API::EError Error = API::EError::None;
	/// Whether Core performed observable effects before returning.
	bool bCommitted = false;
};

/// A handler's decision. Writes and cancellation require the declared grant.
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
 */
template <class T> using TNext = TFunction<TCoreResult<T>(T)>;

/// Typed callbacks stored by a resolved scalar handler.
template <class T, class... TContext> struct THandlerCalls
{
	TFunction<THookDecision<T>(TContext..., T)> Hook;
	TFunction<API::EError(TContext..., T)> Event;
	TFunction<TCoreResult<T>(TContext..., T, const TNext<T>&)> Wrap;
	TFunction<TCoreResult<T>(TContext..., T)> Replace;
};

/// One resolved handler bound to its original owner and exact signature.
struct FHandler
{
	TWeakObjectPtr<UObject> Owner;
	TWeakObjectPtr<UObject> Target;
	TSharedPtr<const void> Identity;
	FName Function;
	FString ModId;
	FName Key;
	FOrder Order;
	TFunction<TModResult<FPayload>(const FPayload&, const TSharedRef<const uint8>&)> Project;
	EStage Stage = EStage::Event;
	EOperation Operations = EOperation::None;
	TFunction<FHookDecision(float)> Hook;
	TFunction<API::EError(float)> Event;
	uint64 Serial = 0;
	float CancelValue = 0;
	/// Restricts an inherited callback to compatible source objects.
	TFunction<bool(const UObject&)> MatchesSource;

public:
	/// Installs callbacks matching the contract's generated scalar type.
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
	/// Installs callbacks that receive the source of each dispatch.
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
	/// Whether the selected stage and operation have a callable handler.
	bool HasCallback() const
	{
		if (Stage == EStage::On)
		{
			return Operations == EOperation::Wrap ? bHasWrap : Operations == EOperation::Replace && bHasReplace;
		}
		return Stage == EStage::Event ? bHasEvent || Event : bHasHook || Hook;
	}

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
	EScalar Scalar = EScalar::Float;
	bool bHasHook = false;
	bool bHasEvent = false;
	bool bHasWrap = false;
	bool bHasReplace = false;
	TSharedPtr<const void> TypedCalls;
};

/// Revocation identity, valid only for the issuing World generation.
struct FSubscription
{
	FName Id;
	uint64 Generation = 0;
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
	/// Takes ownership of an immutable generated definition.
	explicit FChannel(FDefinition InDefinition) : Definition(MoveTemp(InDefinition))
	{
	}

	/// Returns the registered definition.
	const FDefinition& GetDefinition() const
	{
		return Definition;
	}

public:
	/// Stages a handler and returns its serial, or rejects a conflict.
	TModResult<uint64> Add(FHandler Handler);
	/// Withdraws a serial only from its owner and optional target.
	void Remove(UObject& Owner, uint64 Serial, const UObject* Target);
	/// Builds ordered snapshots and reports cycles or competing replacements.
	bool Build(FString& Detail);
	/// Installs the snapshots after all channels build successfully.
	void Publish();
	/// Drops staged edits while preserving immediate Event removals.
	void Discard();
	/// Appends a fingerprint input describing the currently published order.
	void DescribeOrder(TArray<FString>& Out) const;
	/// Checks the handler in the published or staged set, as requested.
	bool Contains(const UModInstance& Owner, uint64 Serial, bool bPublished) const;
	template <class T>
	THookResult<T> Invoke(UObject& Source, T Value, TFunctionRef<TCoreResult<T>(T)> Core,
	                      TFunctionRef<bool(T)> ValidateInput, TFunctionRef<bool(T)> ValidateResult);
	/// Delivers to live listeners and logs listener errors without aborting.
	template <class T> API::EError Emit(UObject& Source, T Value);

private:
	using FSnapshot = TArray<TSharedPtr<FHandler>>;
	TSharedPtr<const FSnapshot> Pre;
	TSharedPtr<const FSnapshot> Post;
	TSharedPtr<const FSnapshot> On;
	TSharedPtr<const FSnapshot> Events;
	TSharedPtr<const FSnapshot> PendingPre;
	TSharedPtr<const FSnapshot> PendingPost;
	TSharedPtr<const FSnapshot> PendingOn;
	TSharedPtr<const FSnapshot> PendingEvents;
	FSnapshot Desired;
	TSet<FObjectKey> Invoking;
	FDefinition Definition;
	uint64 LastSerial = 0;
	bool bPublishing = false;
	TSet<uint64> ImmediatelyRemoved;
};

/// A cached link from a host call site to the current World's channel.
struct FEndpoint
{
	TWeakObjectPtr<UWorld> World;
	TWeakPtr<FChannel> Channel;
	TWeakPtr<FModExtensionWorld> State;
	FName Id;
};

/// Installs generated definitions in a World before it can become ready.
class MODAPI_API FGeneratedRegistration
{
public:
	/// Appends a generated module's immutable definitions.
	using FDescribe = void (*)(TArray<FDefinition>&);

public:
	explicit FGeneratedRegistration(FDescribe InDescribe);
	~FGeneratedRegistration();
	static void DescribeAll(TArray<FDefinition>& Out);

private:
	static FGeneratedRegistration* First;
	FGeneratedRegistration* Next;
	FDescribe Describe;
};
} // namespace Mod::Extension
