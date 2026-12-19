// Copyright (c) 2026 Nelaric Contributors
/** @file LuaLayout.h
 * @brief Translate a trusted channel projection into the same ordered fields
 * for LuaLS and the VM.
 */
#pragma once
#include "ModContract.h"
#include "Serialization/JsonSerializer.h"

namespace Mod::Lua
{
/** @brief Compute the fixed payload size.
 * @param Type Declared wire type.
 * @return Packed size of a fixed-width SDK scalar, zero for non-scalars.
 */
inline uint32 WidthOf(const FString& Type)
{
	if (Type == TEXT("bool") || Type == TEXT("int8") || Type == TEXT("uint8"))
		return 1;
	if (Type == TEXT("int16") || Type == TEXT("uint16"))
		return 2;
	if (Type == TEXT("int32") || Type == TEXT("uint32") || Type == TEXT("float"))
		return 4;
	if (Type == TEXT("int64") || Type == TEXT("uint64") || Type == TEXT("double") || Type.StartsWith(TEXT("object:")))
		return 8;
	return 0;
}

/// Logical arguments and result slot of a single published Hook or Event.
struct FLayout
{
	/// Nested fields, in the order encoded by the game.
	Env::FServiceDesc Types;
	/// Scalars, object views, struct records or a native call tuple.
	Env::FOperationDesc Method;
	/// Size passed to dynamic subscriptions.
	uint32 Width = 0;
	/** @brief Native calls have a separate result slot, including a reserved byte
	 * for void.
	 */
	bool bNative = false;

	/** @brief Decode metadata from the compiled catalog. Discard the whole object
	 * on failure.
	 * @param Channel Published channel with an exact SDK signature.
	 * @return True for a supported, fully described projection.
	 */
	bool Read(const Env::FChannelDesc& Channel)
	{
		FString Value = Channel.InputType;
		Method.Id = Channel.Id;
		Method.Signature = Channel.Signature;
		if (!Channel.Payload.IsEmpty())
		{
			TSharedPtr<FJsonObject> Json;
			if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Channel.Payload), Json) || !Json)
				return false;
			const FString Kind = Json->GetStringField(TEXT("kind"));
			if (Kind == TEXT("NativeCall"))
			{
				bNative = true;
				for (const auto& Arg : Json->GetArrayField(TEXT("arguments")))
				{
					const FString Type = Arg->AsString();
					if (!WidthOf(Type))
						return false;
					Width += WidthOf(Type);
					Method.Inputs.Add({FString::Printf(TEXT("arg%d"), Method.Inputs.Num() + 1), Type});
				}
				Method.Result = Json->GetStringField(TEXT("result"));
				const auto Size = Method.Result == TEXT("void") ? 1u : WidthOf(Method.Result);
				Width += Size;
				return Size != 0;
			}
			if (Kind == TEXT("Object"))
			{
				Value = TEXT("object:") + Json->GetStringField(TEXT("viewId"));
			}
			else if (Kind == TEXT("Struct"))
			{
				const FString Layout = Json->GetStringField(TEXT("layout"));
				Value = TEXT("Record");
				int32 Cursor = 0;
				if (!Record(Layout, Cursor, Value, 0) || Cursor != Layout.Len())
					return false;
			}
			else
				return false;
		}
		if (!Width)
			Width = WidthOf(Value);
		Method.Inputs.Add({TEXT("value"), Value});
		Method.Result = Value;
		return Width != 0;
	}

private:
	/** @brief Read nested structure fields.
	 * @param Cursor In/out offset in the serialized field layout.
	 * @param Depth Current nesting depth in the struct layout.
	 * @param Id Exact published identifier.
	 * @param Source Published struct layout.
	 * @return True after parsing one bounded brace-delimited record in published
	 * wire order.
	 */
	bool Record(const FString& Source, int32& Cursor, const FString& Id, int32 Depth)
	{
		static const TMap<FString, FString> Scalars = {
		    {TEXT("FloatProperty"), TEXT("float")}, {TEXT("DoubleProperty"), TEXT("double")},
		    {TEXT("IntProperty"), TEXT("int32")},   {TEXT("Int64Property"), TEXT("int64")},
		    {TEXT("BoolProperty"), TEXT("bool")},   {TEXT("ByteProperty"), TEXT("uint8")}};
		if (Depth >= 8 || Cursor >= Source.Len() || Source[Cursor++] != '{')
			return false;
		Env::FTypeDesc Type;
		Type.Id = Id;
		while (Cursor < Source.Len() && Source[Cursor] != '}')
		{
			const int32 Colon = Source.Find(TEXT(":"), ESearchCase::CaseSensitive, ESearchDir::FromStart, Cursor);
			if (Colon <= Cursor || Colon + 1 >= Source.Len())
				return false;
			const FString Name = Source.Mid(Cursor, Colon - Cursor);
			Cursor = Colon + 1;
			FString Field;
			if (Source[Cursor] == '{')
			{
				Field = Id + TEXT(".") + Name;
				if (!Record(Source, Cursor, Field, Depth + 1))
					return false;
			}
			else
			{
				const int32 End = Source.Find(TEXT(";"), ESearchCase::CaseSensitive, ESearchDir::FromStart, Cursor);
				if (End <= Cursor)
					return false;
				Field = Scalars.FindRef(Source.Mid(Cursor, End - Cursor));
				if (Field.IsEmpty())
					return false;
				Width += WidthOf(Field);
				Cursor = End;
			}
			if (Cursor >= Source.Len() || Source[Cursor++] != ';')
				return false;
			Type.Fields.Add({Name, Field});
		}
		if (Type.Fields.IsEmpty() || Cursor >= Source.Len() || Source[Cursor++] != '}')
			return false;
		Types.Types.Add(MoveTemp(Type));
		return true;
	}
};
} // namespace Mod::Lua
