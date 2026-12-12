// Copyright (c) 2026 Nelaric Contributors
/** @file ModExtensionPayload.h
 * @brief Defines extension payload storage and reflected field access.
 * @details Part of the ModAPICore module.
 */
#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "ModAPIObject.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "UObject/StrongObjectPtr.h"

class UWorld;

namespace Mod::Extension
{
/// One World payload with owned struct storage or a weak object identity.
class MODAPICORE_API FPayload
{
public:
	/// Creates an empty payload.
	FPayload() = default;
	/** @brief Copies a value of the supplied struct type into owned storage.
	 * @param Type Script struct supplied to the payload.
	 * @param Value Input supplied for the generated API and extension runtime.
	 * @return Payload result for from struct.
	 */
	static FPayload FromStruct(const UScriptStruct& Type, const void* Value);
	/** @brief Copies a reflected native struct into owned storage.
	 * @param Value Input supplied for the generated API and extension runtime.
	 * @tparam T Value type carried or operated on by this template.
	 * @return Payload result for from struct.
	 */
	template <class T> static FPayload FromStruct(const T& Value)
	{
		return FromStruct(*T::StaticStruct(), &Value);
	}
	/** @brief Captures an object weakly for the duration of the World operation.
	 * @param Value Object supplied to the payload.
	 * @return Payload result for from object.
	 */
	static FPayload FromObject(const UObject* Value);
	/** @brief Takes ownership of the packed input and result bytes for a C++ Hook.
	 * @param Value Sequence of values supplied to the payload.
	 * @return Payload result for from native call.
	 */
	static FPayload FromNativeCall(TArray<uint8> Value);
	/** @brief Borrows the packed Hook bytes until this payload changes or dies.
	 * @return Const array view result for native call.
	 */
	TConstArrayView<uint8> GetNativeCall() const
	{
		return NativeCall;
	}
	/** @brief Reads a copied struct while this payload remains alive.
	 * @return Reference to the struct.
	 */
	const FInstancedStruct& GetStruct() const
	{
		return Struct;
	}
	/** @brief Copies the installed callback view, or returns BindingExpired.
	 * @return Result containing the object binding or an API error.
	 */
	TModResult<API::FObjectBinding> GetObjectView() const
	{
		return View ? TModResult<API::FObjectBinding>::Success(*View)
		            : TModResult<API::FObjectBinding>::Failure(API::EError::BindingExpired);
	}

public:
	/** @brief Borrows the weakly held object while it remains live.
	 * @return Object result for object.
	 */
	const UObject* GetObject() const
	{
		return Object.Get();
	}
	/** @brief Distinguishes an explicit null payload from an expired object.
	 * @return True when the null object condition holds.
	 */
	bool IsNullObject() const
	{
		return Object.IsExplicitlyNull();
	}
	/** @brief Installs the caller-specific view used during callback dispatch.
	 * @param Binding Binding supplied for the current operation.
	 */
	void SetView(API::FObjectBinding Binding)
	{
		View = MoveTemp(Binding);
	}

private:
	/// Records the struct selected for the payload.
	FInstancedStruct Struct;
	/// Weak Unreal object reference for the object in the payload.
	TWeakObjectPtr<const UObject> Object;
	/// Records the view selected for the payload.
	TOptional<API::FObjectBinding> View;
	/// Collection of native call tracked by the payload.
	TArray<uint8> NativeCall;
};

/// The reflected identity and generated validation for a payload projection.
struct FPayloadType
{
	/// Exact script struct path, when used by the contract.
	FSoftObjectPath Struct;
	/// Exact UObject class path, when used by the contract.
	FSoftClassPath Object;
	/// Generated member schema for Blueprint and C ABI value copies.
	FString Layout;
	/// Generated SDK struct name for a value payload.
	FName BlueprintType;
	/// Generated read-only view identity for a UObject payload.
	FName TypeId;
	/// Calling-table signature of that view.
	FString Signature;
	/// Packed arguments and result size for a C++ Hook.
	int32 NativeCallSize = 0;

	/** @brief Reports whether the current value is struct.
	 * @return True when the payload describes a reflected struct.
	 */
	bool IsStruct() const
	{
		return !Struct.IsNull();
	}
	/** @brief Reports whether the current value is object.
	 * @return True when the payload describes a reflected object.
	 */
	bool IsObject() const
	{
		return !Object.IsNull();
	}
	/** @brief Checks a payload against the published size or reflected type.
	 * @param Value Hook bytes, struct value or weak object payload.
	 * @param World World allowed to own a non-null object payload.
	 * @return Whether size or type matches and any object remains usable.
	 * @details Explicit null objects are valid. An expired object is rejected.
	 */
	MODAPICORE_API bool Matches(const FPayload& Value, const UWorld* World) const;
	/** @brief Checks the generated SDK value fields against the host contract.
	 * @param Type Script struct supplied to the payload type.
	 * @return True when the blueprint condition holds.
	 */
	MODAPICORE_API bool MatchesBlueprint(const UScriptStruct& Type) const;
	/** @brief Validates and retains the reflected type for dispatch.
	 * @return Whether the generated contract is supported.
	 * @details May synchronously load the declared struct or class.
	 */
	MODAPICORE_API bool Prepare();

private:
	/// Records the blueprint layout selected for the payload type.
	FString BlueprintLayout;
	/// Keeps the struct type alive while the payload type owns this record.
	TStrongObjectPtr<UScriptStruct> StructType;
	/// Keeps the object type alive while the payload type owns this record.
	TStrongObjectPtr<UClass> ObjectType;
};

/** @brief Describes the supported reflected fields of a host value struct.
 * @param Struct Struct supplied for the current operation.
 * @return Text result for describe payload struct.
 */
MODAPICORE_API FString DescribePayloadStruct(const UScriptStruct& Struct);
} // namespace Mod::Extension
