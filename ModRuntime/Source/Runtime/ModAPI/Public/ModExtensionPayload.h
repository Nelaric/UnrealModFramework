// Copyright (c) 2026 Nelaric Contributors
/** @file ModExtensionPayload.h */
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
class MODAPI_API FPayload
{
public:
	/// Creates an empty payload.
	FPayload() = default;
	/// Copies a value of the supplied struct type into owned storage.
	static FPayload FromStruct(const UScriptStruct& Type, const void* Value);
	/// Copies a reflected native struct into owned storage.
	template <class T> static FPayload FromStruct(const T& Value)
	{
		return FromStruct(*T::StaticStruct(), &Value);
	}
	/// Captures an object weakly for the duration of the World operation.
	static FPayload FromObject(const UObject* Value);
	/// Takes ownership of the packed input and result bytes for a C++ Hook.
	static FPayload FromNativeCall(TArray<uint8> Value);
	/// Borrows the packed Hook bytes until this payload changes or dies.
	TConstArrayView<uint8> GetNativeCall() const
	{
		return NativeCall;
	}
	/// Reads a copied struct while this payload remains alive.
	const FInstancedStruct& GetStruct() const
	{
		return Struct;
	}
	/// Copies the installed callback view, or returns BindingExpired.
	TModResult<API::FObjectBinding> GetObjectView() const
	{
		return View ? TModResult<API::FObjectBinding>::Success(*View)
		            : TModResult<API::FObjectBinding>::Failure(API::EError::BindingExpired);
	}

public:
	/// Borrows the weakly held object while it remains live.
	const UObject* GetObject() const
	{
		return Object.Get();
	}
	/// Distinguishes an explicit null payload from an expired object.
	bool IsNullObject() const
	{
		return Object.IsExplicitlyNull();
	}
	/// Installs the caller-specific view used during callback dispatch.
	void SetView(API::FObjectBinding Binding)
	{
		View = MoveTemp(Binding);
	}

private:
	FInstancedStruct Struct;
	TWeakObjectPtr<const UObject> Object;
	TOptional<API::FObjectBinding> View;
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

	bool IsStruct() const
	{
		return !Struct.IsNull();
	}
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
	MODAPI_API bool Matches(const FPayload& Value, const UWorld* World) const;
	/// Checks the generated SDK value fields against the host contract.
	MODAPI_API bool MatchesBlueprint(const UScriptStruct& Type) const;
	/** @brief Validates and retains the reflected type for dispatch.
	 * @return Whether the generated contract is supported.
	 * @details May synchronously load the declared struct or class.
	 */
	MODAPI_API bool Prepare();

private:
	FString BlueprintLayout;
	TStrongObjectPtr<UScriptStruct> StructType;
	TStrongObjectPtr<UClass> ObjectType;
};

/// Describes the supported reflected fields of a host value struct.
MODAPI_API FString DescribePayloadStruct(const UScriptStruct& Struct);
} // namespace Mod::Extension
