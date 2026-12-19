// Copyright (c) 2026 Nelaric Contributors
/** @file ModContract.h
 * @brief Language-neutral v1 value and method descriptions used by the
 * host and the author SDK.
 */
#pragma once

#include "CoreMinimal.h"

/** @brief Only data crosses the language boundary. Reflected classes and VM
 * functions remain backend-owned.
 */
namespace Mod::Env
{
/// One field or parameter in declaration order.
struct FFieldDesc
{
	/// Stable identifier in this record.
	FString Name;
	/// Scalar, qualified value type, or explicitly borrowed game object type.
	FString Type;
};

/// One named value type. Records contain fields, enums contain signed values.
struct FTypeDesc
{
	/// Identity qualified by the declaring Mod, independent of the provider.
	FString Id;
	/// Ordered record fields, empty for an enum.
	TArray<FFieldDesc> Fields;
	/// Symbol to integer projection, empty for a record.
	TMap<FString, int64> Enumerators;
};

/// A method's complete projection. Async calls take copied values only.
struct FOperationDesc
{
	/// Name exposed to the author.
	FString Name;
	/// Stable export identity used for dispatch.
	FString Id;
	/// Exact projection digest, independent of a language's native ABI.
	FString Signature;
	/// Input fields in wire order.
	TArray<FFieldDesc> Inputs;
	/// A value type ID or void.
	FString Result;
	/// True when a completion replaces the immediate return value.
	bool bAsync = false;
};

/** @brief One binding to a service interface. Different bindings may
 * implement the same interface.
 */
struct FServiceDesc
{
	/// Globally unique published service name.
	FString Name;
	/** @brief Contract identity. Only game-published interfaces may omit a
	 * declaring Mod GUID.
	 */
	FString TypeId;
	/// Digest of the complete interface or published game table.
	FString Signature;
	/// True for session services that survive map travel.
	bool bGameInstance = false;
	/// The declaring authority is the game's live catalog.
	bool bGameInterface = false;
	/// Public value types transitively used by the signature.
	TArray<FTypeDesc> Types;
	/// Published operation signatures.
	TArray<FOperationDesc> Methods;

	/** @brief Compare local record layouts to their public declarations.
	 * @param Local Types materialized by the language adapter. Types
	 * imported directly from this contract need no second definition.
	 * @return False on a changed identifier, field order or enum value.
	 */
	bool MatchesTypes(TConstArrayView<FTypeDesc> Local) const
	{
		for (const auto& Actual : Local)
		{
			const auto* Declared = FindType(Actual.Id);
			if (!Declared || Declared->Fields.Num() != Actual.Fields.Num() ||
			    Declared->Enumerators.Num() != Actual.Enumerators.Num())
			{
				return false;
			}
			for (int32 Index = 0; Index < Actual.Fields.Num(); ++Index)
			{
				const auto& Field = Declared->Fields[Index];
				if (!Field.Name.Equals(Actual.Fields[Index].Name, ESearchCase::CaseSensitive) ||
				    !Field.Type.Equals(Actual.Fields[Index].Type, ESearchCase::CaseSensitive))
				{
					return false;
				}
			}
			for (const auto& Pair : Actual.Enumerators)
			{
				const auto* Value = Declared->Enumerators.Find(Pair.Key);
				if (!Value || *Value != Pair.Value)
				{
					return false;
				}
			}
		}
		return true;
	}

	/** @brief Look up a method in the pinned contract.
	 * @param Method Exact author-facing method name.
	 * @return Borrowed definition, null for unknown or differently cased names.
	 */
	const FOperationDesc* FindMethod(const FString& Method) const
	{
		return Methods.FindByPredicate([&](const FOperationDesc& Entry)
		                               { return Entry.Name.Equals(Method, ESearchCase::CaseSensitive); });
	}

	/** @brief Look up a declared value type.
	 * @param Id Fully qualified identifier.
	 * @return Borrowed definition, null for an unknown type.
	 */
	const FTypeDesc* FindType(const FString& Id) const
	{
		return Types.FindByPredicate([&](const FTypeDesc& Type)
		                             { return Type.Id.Equals(Id, ESearchCase::CaseSensitive); });
	}
};
/** @brief A game operation approved by the SDK. Its target must be supplied
 * as a scoped handle.
 */
struct FGameOperation
{
	FString TargetType;
	FString Scope;
	FString Stage;
	TArray<FString> Permissions;
	FOperationDesc Method;
};

/** @brief A published game channel. Composite payloads retain the catalog
 * layout used to generate each SDK.
 */
struct FChannelDesc
{
	FString Id;
	FString Signature;
	FString SourceType;
	FString InputType;
	FString Payload;
	TArray<FString> Stages;
	/// Published SDK spelling for adapters that bind callbacks by name.
	FString Member;
	/// Whether the game author explicitly allows an On continuation.
	bool bWrap = false;
	/// Whether Post can produce a replacement result.
	bool bModifyResult = false;
};

/** @brief Immutable game-side binding data for all enabled executors. A Mod
 * cannot extend the game table.
 */
struct FGameCatalog
{
	/// Stable public type IDs, including types with no operations.
	TArray<FString> Types;
	/// Operations indexed by their exact export ID.
	TMap<FString, FGameOperation> Operations;
	/// Events and Hooks indexed by public channel ID.
	TMap<FString, FChannelDesc> Channels;
	/// Game-authorized interfaces indexed by type ID.
	TMap<FString, FServiceDesc> Services;
	/** @brief Public SDK class names keyed by stable type ID, including channel-
	 * only sources.
	 */
	TMap<FString, FString> ClassNames;
	/// Published parent names for inherited SDK views.
	TMap<FString, FString> BaseNames;
};
} // namespace Mod::Env
