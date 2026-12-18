// Copyright (c) 2026 Nelaric Contributors
/** @file ModReflectedService.h
 * @brief Shared reflection rules for authoring and admitting a service
 * method.
 */
#pragma once

#include "ModContract.h"
#include "UObject/UnrealType.h"

namespace Mod::Env::Reflection
{
/** @brief Resolve a native SDK view class to its published type without
 * reading cooked metadata.
 */
using FViewId = TFunctionRef<FString(const UClass*)>;

/** @brief A function may return a single explicit output pin, including a
 * user-defined record.
 * @param Property Reflected pin or record field.
 * @return True for a return value or an output-only parameter.
 */
inline bool IsResult(const FProperty& Property)
{
	return Property.HasAnyPropertyFlags(CPF_ReturnParm) ||
	       (Property.HasAnyPropertyFlags(CPF_OutParm) &&
	        !Property.HasAnyPropertyFlags(CPF_ReferenceParm | CPF_ConstParm));
}

/** @brief Select the v1 wire scalar corresponding to the reflected
 * property.
 * @param Property Reflected pin or record field.
 * @return A scalar type ID, or empty for a non-scalar.
 */
inline FString Scalar(const FProperty& Property)
{
	if (Property.IsA<FBoolProperty>())
		return TEXT("bool");
	if (Property.IsA<FIntProperty>())
		return TEXT("int32");
	if (Property.IsA<FInt64Property>())
		return TEXT("int64");
	if (Property.IsA<FFloatProperty>())
		return TEXT("float");
	if (Property.IsA<FDoubleProperty>())
		return TEXT("double");
	if (Property.IsA<FStrProperty>())
		return TEXT("string");
	if (const auto* Byte = CastField<FByteProperty>(&Property))
	{
		return Byte->Enum ? TEXT("int64") : TEXT("uint8");
	}
	if (Property.IsA<FEnumProperty>())
		return TEXT("int64");
	return {};
}

/** @brief Extract a closed, ordered set of types. References to arbitrary
 * Unreal objects are never accepted.
 * @param Depth Current nesting depth, bounded by the wire contract.
 * @param Namespace Canonical GUID of the type declaration owner.
 * @param Property Reflected pin or record field.
 * @param Service Receives any value types referenced by the method.
 * @param ViewId Maps a published view class to its game type ID.
 * @return A wire type ID, or empty on unsupported input.
 */
inline FString Describe(const FProperty& Property, const FString& Namespace, FServiceDesc& Service, FViewId ViewId,
                        int32 Depth = 0)
{
	if (Depth > 16 || Property.ArrayDim != 1)
	{
		return {};
	}
	if (const auto* View = CastField<FObjectProperty>(&Property))
	{
		const auto Id = ViewId(View->PropertyClass);
		return Id.IsEmpty() ? FString{} : TEXT("object:") + Id;
	}
	const auto* Struct = CastField<FStructProperty>(&Property);
	const auto* Byte = CastField<FByteProperty>(&Property);
	const auto* Enum = CastField<FEnumProperty>(&Property);
	const UEnum* Symbols = Enum ? Enum->GetEnum() : Byte ? Byte->Enum.Get() : nullptr;
	if (!Struct && !Symbols)
	{
		return Scalar(Property);
	}
	const FString Id = Namespace + TEXT(".") + (Struct ? Struct->Struct->GetName() : Symbols->GetName());
	if (Service.FindType(Id))
	{
		return Id;
	}
	FTypeDesc Type;
	Type.Id = Id;
	if (Symbols)
	{
		for (int32 Index = 0; Index < Symbols->NumEnums(); ++Index)
		{
			if (Index + 1 < Symbols->NumEnums() || !Symbols->ContainsExistingMax())
			{
				Type.Enumerators.Add(Symbols->GetNameStringByIndex(Index), Symbols->GetValueByIndex(Index));
			}
		}
	}
	else
	{
		for (TFieldIterator<FProperty> It(Struct->Struct); It; ++It)
		{
			auto FieldType = Describe(**It, Namespace, Service, ViewId, Depth + 1);
			if (FieldType.IsEmpty())
			{
				return {};
			}
			Type.Fields.Add({It->GetAuthoredName(), MoveTemp(FieldType)});
		}
	}
	Service.Types.Add(MoveTemp(Type));
	return Id;
}

/** @brief Extract a public instance method without executing Blueprint
 * bytecode.
 * @param Function Reflected function on a concrete SDK implementation.
 * @param Method Receives the reflected projection on success.
 * @param Namespace Canonical GUID of the type declaration owner.
 * @param Service Receives any value types referenced by the method.
 * @param ViewId Maps a published view class to its game type ID.
 * @return True if all pins have a supported projection.
 */
inline bool DescribeFunction(const UFunction& Function, const FString& Namespace, FServiceDesc& Service,
                             FOperationDesc& Method, FViewId ViewId)
{
	if (Function.HasAnyFunctionFlags(FUNC_Native | FUNC_Net | FUNC_Exec | FUNC_Static | FUNC_Delegate | FUNC_Event |
	                                 FUNC_Private | FUNC_Protected))
	{
		return false;
	}
	Method.Name = Function.GetName();
	Method.Result = TEXT("void");
	for (TFieldIterator<FProperty> It(&Function); It && It->HasAnyPropertyFlags(CPF_Parm); ++It)
	{
		const FString Type = Describe(**It, Namespace, Service, ViewId);
		if (Type.IsEmpty())
		{
			return false;
		}
		if (IsResult(**It))
		{
			if (Method.Result != TEXT("void"))
			{
				return false;
			}
			Method.Result = Type;
		}
		else
		{
			Method.Inputs.Add({It->GetName(), Type});
		}
	}
	return true;
}
} // namespace Mod::Env::Reflection
