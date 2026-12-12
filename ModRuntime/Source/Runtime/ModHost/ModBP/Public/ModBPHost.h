// Copyright (c) 2026 Nelaric Contributors
/** @file ModBPHost.h
 * @brief Game-side Blueprint adapter. Nothing in this interface is a guest import.
 * @details Only the game thread may activate, inspect or dispatch implementations.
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
	/// Borrow a GameInstance or World until this stack object is destroyed.
	explicit FScopedActivation(UObject& Outer);
	/// Restore the suspended activation. No instance ownership is transferred.
	~FScopedActivation() override;
	FScopedActivation(const FScopedActivation&) = delete;
	FScopedActivation& operator=(const FScopedActivation&) = delete;

	/// Borrow the created object for this scope, or null for an unknown ID.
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

/// Visits the generated native SDK classes and their published IDs synchronously.
using FVisitParents = void (*)(TFunctionRef<void(UClass*, const TCHAR*)>);
/// Supplies one verified override's operation, signature, stage and Execute name.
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
	/// Borrow the native catalog functions until module teardown.
	FSDKRegistration(FVisitParents Visit, FDescribeClass Describe);
	/// Detach the functions before unloading the generated module.
	~FSDKRegistration();
	FSDKRegistration(const FSDKRegistration&) = delete;
	FSDKRegistration& operator=(const FSDKRegistration&) = delete;
};

/** @brief Resolve a published native parent without loading a Mod asset.
 * @return A borrowed SDK class, or null for an unknown or ambiguous identity.
 */
MODBP_API UClass* FindParent(const FString& ParentTypeId, Env::EScope Scope);

/// True only for the host-assigned receiver in the innermost live callback.
MODBP_API bool IsCurrentOwner(const UObject* Owner);

/** @brief Borrow a matching Event's projected input for synchronous decoding.
 * @return Empty outside this receiver's matching event. The view expires at
 * callback return and must not be stored or exposed as a Blueprint value.
 */
MODBP_API TConstArrayView<uint8> EventInput(const UObject* Owner, const TCHAR* OperationId, const TCHAR* SignatureId);

/** @brief Run a host-validated manual subscription inside its live ModEnv frame.
 * @pre ModEnv has checked the subscription, source, receiver and signature.
 * @details Borrow all arguments for this synchronous call. The host chooses
 * and invokes the delegate. Deliver reports whether it actually ran. Failure
 * returns a diagnostic and the previous frame is restored on every exit.
 */
MODBP_API bool DispatchSubscription(UObject& Owner, const Env::FCall& Call, Env::IModCallContext& Context,
                                   TFunctionRef<bool()> Deliver, FString& OutError);

/** @brief Builds a single SDK input using the published little-endian projection.
 * @details Holds copied values only. A failed append invalidates the request.
 * The context and target are resolved by native SDK bindings on the game thread.
 */
class MODBP_API FArguments final
{
public:
	/// Start with the host-issued target token. Only the object token crosses the boundary.
	explicit FArguments(uint64 Target);

	/// Append a declared scalar in little-endian order, with a canonical boolean.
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

	/// Copy bounded UTF-8 text without a terminator. Embedded nulls are rejected.
	void AddText(const FString& Text);
	/// Resolve an engine-object argument by an approved alias in the current owner frame.
	void AddAlias(const UObject* Owner, const FString& Alias, const TCHAR* Type);
	/// Submit the current request. Clears Output on encoding, authorization or execution failure.
	bool Call(const UObject* Owner, const TCHAR* OperationId, const TCHAR* SignatureId, TArray<uint8>& Output) const;

	/// Read exactly one scalar result. A type or size mismatch leaves Value zeroed.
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

	/// Consume a single scalar from a packed event struct. Failure does not advance Input.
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
	/// Reject a field exceeding the remaining frame budget before appending it.
	bool ReserveField(int32 Size);
	/// Owned input, never retained by the dispatch frame.
	TArray<uint8> Bytes;
	/// Sticky failure prevents a partially encoded call from being committed.
	bool bValid = true;
};

/** @brief Forward one generated API request through the active ModEnv frame.
 * @details Input is borrowed for the call. The owner comes from the bound SDK
 * wrapper. Failure leaves Output empty and never falls back to a native query.
 */
MODBP_API bool Invoke(const UObject* Owner, const TCHAR* OperationId, const TCHAR* SignatureId,
                     TConstArrayView<uint8> Input, TArray<uint8>& Output);

/** @brief Continue the active On callback with its original projected input.
 * @details Called by the host's ContinueBehavior bridge. The guest cannot
 * choose the channel, instance, arguments or continuation. Returns false
 * with a diagnostic outside that owner's frame or on downstream failure.
 */
MODBP_API bool Next(UObject& Owner, FString& OutError);
} // namespace Mod::BP
