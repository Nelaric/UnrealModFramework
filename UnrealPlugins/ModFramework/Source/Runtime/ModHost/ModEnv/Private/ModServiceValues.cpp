// Copyright (c) 2026 Nelaric Contributors
// Convert values field by field. Never marshal a native address, struct layout or Unreal object reference.
#include "ModSdkBindings.h"

#include "ModBehavior.h"
#include "ModReflectedService.h"
#include "ModSdkCallFrame.h"

struct FModServiceView
{
	static bool Transfer(const FObjectProperty& Field, void* Address, const FString& Type, uint64& Token, bool bRead)
	{
		using namespace Mod::Env;
		auto* Frame = Private::ActiveSdkCall;
		if (!Frame || !IsCurrentOwner(Frame->Owner) || !Private::ActiveObjectContext ||
		    !Type.StartsWith(TEXT("object:")) || ViewType(Field.PropertyClass) != Type.RightChop(7))
		{
			return false;
		}
		if (bRead)
		{
			auto* View = UModBehavior::MakeBoundBehavior(Field.PropertyClass, *Frame->Owner,
			                                             *Private::ActiveObjectContext, Token, true);
			Field.SetObjectPropertyValue(Address, View);
			return IsValid(View);
		}
		auto* View = Cast<UModBehavior>(Field.GetObjectPropertyValue(Address));
		if (!IsValid(View) || View->GetBehaviorOwner() != Frame->Owner || View->bReleased || !View->BoundContext)
		{
			return false;
		}
		Token = View->BoundObject;
		return Token != 0;
	}
};

namespace Mod::Env
{
namespace
{
template <typename T> bool TransferScalar(T& Value, TArray<uint8>& Bytes, int32& Offset, bool bRead)
{
	if (bRead)
	{
		if (Offset < 0 || Bytes.Num() - Offset < int32(sizeof(T)))
		{
			return false;
		}
		FMemory::Memcpy(&Value, Bytes.GetData() + Offset, sizeof(T));
	}
	else
	{
		Bytes.Append(reinterpret_cast<const uint8*>(&Value), sizeof(T));
	}
	Offset += sizeof(T);
	return true;
}

template <typename T>
bool TransferInteger(const FNumericProperty& Number, void* Address, TArray<uint8>& Bytes, int32& Offset, bool bRead)
{
	const int64 Input = bRead ? 0 : Number.GetSignedIntPropertyValue(Address);
	T Value = static_cast<T>(Input);
	if (static_cast<int64>(Value) != Input || !TransferScalar(Value, Bytes, Offset, bRead))
	{
		return false;
	}
	if (bRead)
	{
		Number.SetIntPropertyValue(Address, static_cast<int64>(Value));
	}
	return true;
}
} // namespace

bool ServiceValue(const FProperty& Field, void* Address, const FString& Type, const FServiceDesc& Contract,
                  TArray<uint8>& Bytes, int32& Offset, bool bReading)
{
	if (!Address || Field.ArrayDim != 1 || Offset < 0 || Offset > Bytes.Num() || Bytes.Num() > 1024 * 1024)
	{
		return false;
	}
	const auto* Named = Contract.FindType(Type);
	if (const auto* Record = CastField<FStructProperty>(&Field))
	{
		if (!Named || Named->Fields.IsEmpty())
		{
			return false;
		}
		int32 Index = 0;
		for (TFieldIterator<FProperty> It(Record->Struct); It; ++It)
		{
			if (!Named->Fields.IsValidIndex(Index) ||
			    !ServiceValue(**It, It->ContainerPtrToValuePtr<void>(Address), Named->Fields[Index].Type, Contract,
			                  Bytes, Offset, bReading))
			{
				return false;
			}
			++Index;
		}
		return Index == Named->Fields.Num();
	}
	if (const auto* View = CastField<FObjectProperty>(&Field))
	{
		uint64 Token = 0;
		return (!bReading || TransferScalar(Token, Bytes, Offset, true)) &&
		       FModServiceView::Transfer(*View, Address, Type, Token, bReading) &&
		       (bReading || TransferScalar(Token, Bytes, Offset, false));
	}
	if (const auto* Text = CastField<FStrProperty>(&Field))
	{
		if (Type != TEXT("string"))
		{
			return false;
		}
		if (bReading)
		{
			uint32 Size = 0;
			if (!TransferScalar(Size, Bytes, Offset, true) || Size > 4096 || Size > uint32(Bytes.Num() - Offset))
			{
				return false;
			}
			const FUTF8ToTCHAR Chars(reinterpret_cast<const ANSICHAR*>(Bytes.GetData() + Offset), int32(Size));
			Text->SetPropertyValue(Address, FString(Chars.Length(), Chars.Get()));
			Offset += int32(Size);
			return true;
		}
		const FString String = Text->GetPropertyValue(Address);
		const FTCHARToUTF8 Encoded(*String, String.Len());
		uint32 Size = Encoded.Length();
		if (Size > 4096 || !TransferScalar(Size, Bytes, Offset, false))
		{
			return false;
		}
		Bytes.Append(reinterpret_cast<const uint8*>(Encoded.Get()), Size);
		Offset += int32(Size);
		return true;
	}
	if (const auto* Boolean = CastField<FBoolProperty>(&Field))
	{
		uint8 Value = !bReading && Boolean->GetPropertyValue(Address) ? 1 : 0;
		if (Type != TEXT("bool") || !TransferScalar(Value, Bytes, Offset, bReading) || Value > 1)
		{
			return false;
		}
		if (bReading)
		{
			Boolean->SetPropertyValue(Address, Value != 0);
		}
		return true;
	}
	const auto* Enum = CastField<FEnumProperty>(&Field);
	const auto* Number = Enum ? Enum->GetUnderlyingProperty() : CastField<FNumericProperty>(&Field);
	if (!Number)
	{
		return false;
	}
	if (Number->IsFloatingPoint())
	{
		if (Type != Reflection::Scalar(Field))
		{
			return false;
		}
		return Type == TEXT("float") ? TransferScalar(*static_cast<float*>(Address), Bytes, Offset, bReading)
		                             : TransferScalar(*static_cast<double*>(Address), Bytes, Offset, bReading);
	}
	if (Named && !Named->Enumerators.IsEmpty())
	{
		return TransferInteger<int64>(*Number, Address, Bytes, Offset, bReading);
	}
	if (Type == TEXT("int8"))
		return TransferInteger<int8>(*Number, Address, Bytes, Offset, bReading);
	if (Type == TEXT("uint8"))
		return TransferInteger<uint8>(*Number, Address, Bytes, Offset, bReading);
	if (Type == TEXT("int16"))
		return TransferInteger<int16>(*Number, Address, Bytes, Offset, bReading);
	if (Type == TEXT("uint16"))
		return TransferInteger<uint16>(*Number, Address, Bytes, Offset, bReading);
	if (Type == TEXT("int32"))
		return TransferInteger<int32>(*Number, Address, Bytes, Offset, bReading);
	if (Type == TEXT("uint32"))
		return TransferInteger<uint32>(*Number, Address, Bytes, Offset, bReading);
	if (Type == TEXT("int64"))
		return TransferInteger<int64>(*Number, Address, Bytes, Offset, bReading);
	if (Type == TEXT("uint64"))
		return TransferInteger<uint64>(*Number, Address, Bytes, Offset, bReading);
	return false;
}
} // namespace Mod::Env
