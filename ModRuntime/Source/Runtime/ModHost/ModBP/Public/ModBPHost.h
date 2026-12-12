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
	/** @brief Installs this activation above any suspended host frame.
	 * @param Outer Borrowed GameInstance or World for newly created receivers.
	 * @pre The game thread keeps Outer live for the scope's lifetime.
	 */
	explicit FScopedActivation(UObject& Outer);
	/// Restore the suspended activation. No instance ownership is transferred.
	~FScopedActivation() override;
	/// Activation frames own one position in the host's call stack.
	FScopedActivation(const FScopedActivation&) = delete;
	/** @brief Prevents replacement of an active stack frame.
	 * @return No reference can be obtained because assignment is deleted.
	 */
	FScopedActivation& operator=(const FScopedActivation&) = delete;

	/** @brief Looks up a receiver created in the current activation.
	 * @param InstanceId Host-issued ID assigned during instance creation.
	 * @return A borrowed receiver, or null for an inactive frame, unknown ID or
	 * expired receiver.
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
	/** @brief Installs the generated game's only native parent catalog.
	 * @param Visit Enumerates live SDK parents with their stable IDs.
	 * @param Describe Reads the actual overrides of a generated class.
	 * @pre Both functions remain valid until the registration is destroyed.
	 * @failure A missing function or duplicate registration is fatal.
	 */
	FSDKRegistration(FVisitParents Visit, FDescribeClass Describe);
	/// Detach the functions before unloading the generated module.
	~FSDKRegistration();
	/// Only one registration can own the installed catalog.
	FSDKRegistration(const FSDKRegistration&) = delete;
	/** @brief Prevents transfer of the installed callback catalog.
	 * @return No reference can be obtained because assignment is deleted.
	 */
	FSDKRegistration& operator=(const FSDKRegistration&) = delete;
};

/** @brief Resolves a host parent without loading a Mod asset.
 * @details Without a generated catalog, only the built-in ModInstance
 * parent in GameInstance scope is available.
 * @param ParentTypeId Case-sensitive published native parent ID.
 * @param Scope Lifetime required of the parent class.
 * @return A borrowed parent, or null outside the game thread or if the
 * entry is missing, ambiguous or incompatible with the scope.
 */
MODBP_API UClass* FindParent(const FString& ParentTypeId, Env::EScope Scope);

/** @brief Tests ownership of the innermost live Blueprint callback.
 * @param Owner Candidate receiver, possibly null.
 * @return True only on the game thread for the active, valid receiver.
 */
MODBP_API bool IsCurrentOwner(const UObject* Owner);

/** @brief Borrows the active event's projected input for decoding.
 * @param Owner Receiver of the current event.
 * @param OperationId Published event ID to match exactly.
 * @param SignatureId Required event signature.
 * @return Empty outside a matching event. The borrowed bytes expire on
 * callback return and must never be exposed as a Blueprint value.
 */
MODBP_API TConstArrayView<uint8> EventInput(const UObject* Owner, const TCHAR* OperationId, const TCHAR* SignatureId);

/** @brief Delivers a manual subscription inside its live ModEnv frame.
 * @param Owner Host-selected receiver in a live World.
 * @param Call Borrowed event identity and projected input.
 * @param Context Borrowed call authority for the duration of delivery.
 * @param Deliver Synchronous host delegate reporting whether it ran.
 * @param OutError Cleared on entry and populated on failure.
 * @pre ModEnv has checked the subscription, source, receiver and signature.
 * @return True after delivery. The previous frame is restored on every
 * exit.
 */
MODBP_API bool DispatchSubscription(UObject& Owner, const Env::FCall& Call, Env::IModCallContext& Context,
                                    TFunctionRef<bool()> Deliver, FString& OutError);

/** @brief Builds a single SDK input using the published little-endian
 * projection.
 * @details Holds copied values only. A failed append invalidates the
 * request.
 * The context and target are resolved by native SDK bindings on the game
 * thread.
 */
class MODBP_API FArguments final
{
public:
	/** @brief Begins a request with the target token.
	 * @param Target Host-issued object token. The context stays on the host.
	 */
	explicit FArguments(uint64 Target);

	/** @brief Appends a scalar in little-endian order with canonical booleans.
	 * @tparam T Arithmetic type of at most eight bytes.
	 * @param Value Declared argument to copy into the owned payload.
	 * @failure Nonfinite values or a size overflow invalidate this request.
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

	/** @brief Appends length-prefixed UTF-8 without a terminator.
	 * @param Text Text to encode, limited to 4096 encoded bytes.
	 * @failure Embedded nulls or a size overflow invalidate this request.
	 */
	void AddText(const FString& Text);
	/** @brief Resolves an object argument in the active receiver's frame.
	 * @param Owner Receiver authorized to look up this alias.
	 * @param Alias Game-approved object name.
	 * @param Type Required published type ID.
	 * @failure Invalid input or a failed token lookup invalidates this request.
	 */
	void AddAlias(const UObject* Owner, const FString& Alias, const TCHAR* Type);
	/** @brief Submits the encoded arguments to the current host frame.
	 * @param Owner Active receiver from the generated wrapper.
	 * @param OperationId Published API operation to invoke.
	 * @param SignatureId Expected signature of that operation.
	 * @param Output Receives result bytes on success and is empty on failure.
	 * @return False on encoding, authorization or invocation failure.
	 */
	bool Call(const UObject* Owner, const TCHAR* OperationId, const TCHAR* SignatureId, TArray<uint8>& Output) const;

	/** @brief Decodes a result containing exactly one projected scalar.
	 * @tparam T Arithmetic result type of at most eight bytes.
	 * @param Output Complete little-endian result buffer.
	 * @param Value Receives the decoded number or zero on failure.
	 * @return False for a size mismatch, noncanonical bool or nonfinite value.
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

	/** @brief Consumes one scalar from a packed event struct.
	 * @tparam T Arithmetic field type of at most eight bytes.
	 * @param Input Remaining event bytes, advanced only on success.
	 * @param Value Receives the decoded scalar on success. Discard on failure.
	 * @return True if the entire field was present and valid.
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
	/** @brief Checks capacity before appending to the owned payload.
	 * @param Size Number of bytes needed for the next field.
	 * @return False for a previous error, a negative width or a request
	 * exceeding the 1 MiB limit. Failure remains sticky.
	 */
	bool ReserveField(int32 Size);
	/// Owned input, never retained by the dispatch frame.
	TArray<uint8> Bytes;
	/// Sticky failure prevents a partially encoded call from being committed.
	bool bValid = true;
};

/** @brief Forwards a generated API request through the active ModEnv frame.
 * @param Owner Receiver chosen by the bound SDK wrapper.
 * @param OperationId Nonempty published API identifier.
 * @param SignatureId Signature required by the generated wrapper.
 * @param Input Serialized arguments borrowed for this synchronous request.
 * @param Output Receives result bytes on success and is empty on failure.
 * @return True if the host accepted and executed the request.
 * @details Failure never falls back to a native query.
 */
MODBP_API bool Invoke(const UObject* Owner, const TCHAR* OperationId, const TCHAR* SignatureId,
                      TConstArrayView<uint8> Input, TArray<uint8>& Output);

/** @brief Continues the active On callback with its original input.
 * @param Owner Receiver supplied by the host's ContinueBehavior bridge.
 * @param OutError Cleared on entry and populated on rejection.
 * @return False outside the owner's On frame or on downstream failure.
 * @details The host retains the channel, instance, arguments and
 * continuation.
 */
MODBP_API bool Next(UObject& Owner, FString& OutError);
} // namespace Mod::BP
