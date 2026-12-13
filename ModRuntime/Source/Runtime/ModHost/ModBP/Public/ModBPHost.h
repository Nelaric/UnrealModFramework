// Copyright (c) 2026 Nelaric Contributors
/** @file ModBPHost.h
 * @brief Game-side Blueprint adapter. Nothing in this interface is a guest
 * import.
 * @details Only the game thread may activate, inspect or dispatch
 * implementations.
 */
#pragma once

#include "ModExecutorModules.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include <type_traits>

/// Synchronous bridges for ModEnv and the game's generated GameExport module.
namespace Mod::BP
{
/** @brief Supplies the host's actual Outer during one environment activation.
 * @details The caller keeps Outer alive. Nested scopes restore the previous
 * activation. A wrong type or an expired Outer causes Create to fail.
 */
class MODBP_API FScopedActivation final : public Env::IBlueprintActivation
{
public:
	/** @brief Borrow a GameInstance or World until this stack object is
	 * destroyed.
	 * @param Outer Engine object that owns the new Blueprint instances.
	 */
	explicit FScopedActivation(UObject& Outer);
	/// Restore the suspended activation. No instance ownership is transferred.
	~FScopedActivation() override;
	/// Keep the activation on its original stack frame.
	FScopedActivation(const FScopedActivation&) = delete;
	FScopedActivation& operator=(const FScopedActivation&) = delete;

	/** @brief Borrow the created object for this scope, or null for an unknown
	 * ID.
	 * @param InstanceId Identifier assigned by ModEnv at activation.
	 * @return The live object for this activation, or null if absent.
	 */
	UObject* FindInstance(uint64 InstanceId) const override;

private:
	friend class FBlueprintExecutor;
	/// Outermost host activation, restored in LIFO order.
	FScopedActivation* Previous;
	/// The engine owns the scope, the activation never extends its lifetime.
	TWeakObjectPtr<UObject> Owner;
	/// Weak index for host registration. ModEnv owns the live instances.
	TMap<uint64, TWeakObjectPtr<UObject>> Created;
};

/** @brief Visits the generated native SDK classes and their published IDs
 * synchronously.
 */
using FVisitParents = void (*)(TFunctionRef<void(UClass*, const TCHAR*)>);
/** @brief Supplies one verified override's operation, signature, stage and
 * Execute name.
 */
using FVisitCallback = TFunctionRef<void(const TCHAR*, const TCHAR*, const TCHAR*, const TCHAR*)>;
/// Returns false for a class outside the generated SDK's direct parent table.
using FDescribeClass = bool (*)(const UClass*, FString&, FString&, FVisitCallback);

/** @brief Registers the game's compiled catalog, never a catalog from a Mod.
 * @details The generated module owns the registration for its lifetime.
 * The functions are called only during class preparation, after UE startup.
 * A second active catalog is an integration error.
 */
class MODBP_API FSDKRegistration final
{
public:
	/** @brief Borrow the native catalog functions until module teardown.
	 * @param Visit Enumerates the SDK's published parent types.
	 * @param Describe Resolves an SDK class and enumerates its overrides.
	 */
	FSDKRegistration(FVisitParents Visit, FDescribeClass Describe);
	/// Detach the functions before unloading the generated module.
	~FSDKRegistration();
	/// Keep ownership of the generated catalog unique.
	FSDKRegistration(const FSDKRegistration&) = delete;
	FSDKRegistration& operator=(const FSDKRegistration&) = delete;
};

/** @brief Resolve a published native parent without loading a Mod asset.
 * @param ParentTypeId Type identifier exported by the game's SDK.
 * @param Scope Lifetime required by the implementation.
 * @return A borrowed SDK class, or null for an unknown or ambiguous
 * identity.
 */
MODBP_API UClass* FindParent(const FString& ParentTypeId, Env::EScope Scope);

/** @brief True only for the host-assigned receiver in the innermost live
 * callback.
 * @param Owner Object claiming the innermost callback frame.
 * @return True when the active frame belongs to this object.
 */
MODBP_API bool IsCurrentOwner(const UObject* Owner);

/** @brief Borrow a matching Event's projected input for synchronous
 * decoding.
 * @param Owner Receiver of the event currently being delivered.
 * @param OperationId Expected event identifier.
 * @param SignatureId Expected event payload signature.
 * @return Empty outside this receiver's matching event. The view expires at
 * callback return and must not be stored or exposed as a Blueprint value.
 */
MODBP_API TConstArrayView<uint8> EventInput(const UObject* Owner, const TCHAR* OperationId, const TCHAR* SignatureId);

/** @brief Run a host-validated manual subscription inside its live ModEnv
 * frame.
 * @pre ModEnv has checked the subscription, source, receiver and signature.
 * @details Borrow all arguments for this synchronous call. The host chooses
 * and invokes the delegate. Deliver reports whether it actually ran.
 * Failure returns a diagnostic and the previous frame is restored on every
 * exit.
 * @param Owner Blueprint object selected by the subscription.
 * @param Call Event identity and projected input from the host.
 * @param Context ModEnv access valid only for this delivery.
 * @param Deliver Synchronous callback that invokes the registered delegate.
 * @param OutError Receives a diagnostic if the operation fails.
 * @return True if delivery reached the matching delegate.
 */
MODBP_API bool DispatchSubscription(UObject& Owner, const Env::FCall& Call, Env::IModCallContext& Context,
                                    TFunctionRef<bool()> Deliver, FString& OutError);

/** @brief Builds a single SDK input using the published little-endian
 * projection.
 * @details Holds copied values only. A failed append invalidates the
 * request. The context and target are resolved by native SDK bindings on
 * the game thread.
 */
class MODBP_API FArguments final
{
public:
	/** @brief Start with the host-issued target token. Only the object token
	 * crosses the boundary.
	 * @param Target Receiver-scoped token for the operation target.
	 */
	explicit FArguments(uint64 Target);

	/** @brief Append a declared scalar in little-endian order, with a canonical
	 * boolean.
	 * @tparam T Arithmetic type defining the wire width.
	 * @param Value Scalar to encode in the next field.
	 */
	template <class T> void Add(T Value)
	{
		static_assert(std::is_arithmetic_v<T> && sizeof(T) <= 8);
		if constexpr (std::is_floating_point_v<T>)
		{
			if (!FMath::IsFinite(Value))
			{
				bValid = false;
				return;
			}
		}
		if constexpr (std::is_same_v<T, bool>)
		{
			Add(static_cast<uint8>(Value ? 1 : 0));
		}
		else if (ReserveField(sizeof(T)))
		{
			uint8 Field[sizeof(T)];
			FMemory::Memcpy(Field, &Value, sizeof(T));
			constexpr int32 Width = sizeof(T);
			for (int32 Index = 0; Index < Width; ++Index)
			{
				Bytes.Add(Field[PLATFORM_LITTLE_ENDIAN ? Index : Width - 1 - Index]);
			}
		}
	}

	/** @brief Copy bounded UTF-8 text without a terminator. Embedded nulls are
	 * rejected.
	 * @param Text String to encode as a length-prefixed UTF-8 field.
	 */
	void AddText(const FString& Text);
	/** @brief Resolve an engine-object argument by an approved alias in the
	 * current owner frame.
	 * @param Owner Receiver whose active frame authorizes the lookup.
	 * @param Alias Published object alias to resolve.
	 * @param Type Expected SDK type of the resolved object.
	 */
	void AddAlias(const UObject* Owner, const FString& Alias, const TCHAR* Type);
	/** @brief Submit the current request. Clears Output on encoding,
	 * authorization or execution failure.
	 * @param Owner Receiver that owns the active callback frame.
	 * @param OperationId Published operation to invoke.
	 * @param SignatureId Expected wire signature of the operation.
	 * @param Output Receives the response bytes, or an empty array on failure.
	 * @return True when the request was encoded, authorized and executed.
	 */
	bool Call(const UObject* Owner, const TCHAR* OperationId, const TCHAR* SignatureId, TArray<uint8>& Output) const;

	/** @brief Read exactly one scalar result. A type or size mismatch leaves
	 * Value zeroed.
	 * @tparam T Expected arithmetic result type.
	 * @param Output Complete scalar payload returned by the host.
	 * @param Value Receives the decoded result, or zero on failure.
	 * @return True for one valid value with exactly the expected width.
	 */
	template <class T> static bool Read(TConstArrayView<uint8> Output, T& Value)
	{
		static_assert(std::is_arithmetic_v<T> && sizeof(T) <= 8);
		Value = {};
		if (Output.Num() != static_cast<int32>(sizeof(T)))
		{
			return false;
		}
		if constexpr (std::is_same_v<T, bool>)
		{
			if (Output[0] > 1)
			{
				return false;
			}
			Value = Output[0] != 0;
		}
		else
		{
			uint8 Field[sizeof(T)];
			for (int32 Index = 0; Index < Output.Num(); ++Index)
			{
				Field[PLATFORM_LITTLE_ENDIAN ? Index : Output.Num() - 1 - Index] = Output[Index];
			}
			FMemory::Memcpy(&Value, Field, sizeof(T));
			if constexpr (std::is_floating_point_v<T>)
			{
				if (!FMath::IsFinite(Value))
				{
					Value = {};
					return false;
				}
			}
		}
		return true;
	}

	/** @brief Consume a single scalar from a packed event struct. Failure does
	 * not advance Input.
	 * @tparam T Arithmetic type of the next event field.
	 * @param Input Remaining event bytes, advanced after a successful read.
	 * @param Value Receives the decoded field on success.
	 * @return True when one complete field was consumed.
	 */
	template <class T> static bool Take(TConstArrayView<uint8>& Input, T& Value)
	{
		constexpr int32 Width = sizeof(T);
		if (Input.Num() < Width || !Read(Input.Slice(0, Width), Value))
		{
			return false;
		}
		Input = Input.RightChop(Width);
		return true;
	}

private:
	/// SDK alias lookups have no receiver prefix.
	FArguments() = default;
	/** @brief Reject a field exceeding the remaining frame budget before
	 * appending it.
	 * @param Size Number of bytes required by the next field.
	 * @return True if the field fits within the remaining request budget.
	 */
	bool ReserveField(int32 Size);
	/// Owned input, never retained by the dispatch frame.
	TArray<uint8> Bytes;
	/// Sticky failure prevents a partially encoded call from being committed.
	bool bValid = true;
};

/** @brief Forward one generated API request through the active ModEnv frame.
 * @details Input is borrowed for the call. The owner comes from the bound
 * SDK wrapper. Failure leaves Output empty and never falls back to a native
 * query.
 * @param Owner SDK wrapper bound to the calling receiver.
 * @param OperationId API operation declared by the wrapper.
 * @param SignatureId Projection expected by the generated binding.
 * @param Input Encoded target token and arguments for this call.
 * @param Output Receives the projected result on success.
 * @return True if the active frame accepted and completed the call.
 */
MODBP_API bool Invoke(const UObject* Owner, const TCHAR* OperationId, const TCHAR* SignatureId,
                      TConstArrayView<uint8> Input, TArray<uint8>& Output);

/** @brief Continue the active On callback with its original projected input.
 * @details Called by the host's ContinueBehavior bridge. The guest cannot
 * choose the channel, instance, arguments or continuation. Returns false
 * with a diagnostic outside that owner's frame or on downstream failure.
 * @param Owner Object requesting continuation of its current callback.
 * @param OutError Receives a diagnostic if the operation fails.
 * @return True if the downstream continuation completed.
 */
MODBP_API bool Next(UObject& Owner, FString& OutError);
} // namespace Mod::BP
