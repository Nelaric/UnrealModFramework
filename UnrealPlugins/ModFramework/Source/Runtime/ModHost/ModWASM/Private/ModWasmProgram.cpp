// Copyright (c) 2026 Nelaric Contributors
// Parse only storage boundaries and the guest-owned description here. The
// engine validates core WASM and supplies authoritative external signatures.
#include "ModWasmProgram.h"
#include "Containers/StringConv.h"

#include <cstring>

namespace Mod::Wasm
{
namespace
{
constexpr uint32 MaxClasses = 1024;
constexpr uint32 MaxBindings = 16384;

/// Cursor over one bounded buffer. Advance only after checking the remainder.
struct FReader
{
	TConstArrayView<uint8> Bytes;

	bool Read(uint32 Count, TConstArrayView<uint8>& Value)
	{
		if (Count > static_cast<uint32>(Bytes.Num()))
		{
			return false;
		}
		Value = Bytes.Left(static_cast<int32>(Count));
		Bytes = Bytes.RightChop(static_cast<int32>(Count));
		return true;
	}

	bool Byte(uint8& Value)
	{
		if (Bytes.IsEmpty())
		{
			return false;
		}
		Value = Bytes[0];
		Bytes = Bytes.RightChop(1);
		return true;
	}

	// WASM section lengths use unsigned LEB128, unlike the guest ABI.
	bool Leb(uint32& Value)
	{
		Value = 0;
		for (uint32 Shift = 0; Shift <= 28; Shift += 7)
		{
			uint8 Part;
			if (!Byte(Part) || (Shift == 28 && (Part & 0xf0)))
			{
				return false;
			}
			Value |= uint32(Part & 0x7f) << Shift;
			if (!(Part & 0x80))
			{
				return true;
			}
		}
		return false;
	}

	bool Word(uint32& Value)
	{
		TConstArrayView<uint8> Data;
		if (!Read(4, Data))
		{
			return false;
		}
		Value = uint32(Data[0]) | uint32(Data[1]) << 8 | uint32(Data[2]) << 16 | uint32(Data[3]) << 24;
		return true;
	}

	bool Name(FString& Value)
	{
		uint32 Count;
		TConstArrayView<uint8> Data;
		return Word(Count) && Read(Count, Data) && ReadName(Data.GetData(), Count, Value);
	}

	bool Names(TArray<FString>& Values)
	{
		uint32 Count;
		if (!Word(Count) || Count > 32)
		{
			return false;
		}
		for (uint32 Index = 0; Index < Count; ++Index)
		{
			if (!Name(Values.AddDefaulted_GetRef()))
			{
				return false;
			}
		}
		return true;
	}

	bool Storage(bool bMemory)
	{
		uint32 Count;
		if (!Leb(Count) || Count > 1 || (bMemory && Count != 1))
		{
			return false;
		}
		if (!Count)
		{
			return Bytes.IsEmpty();
		}
		uint8 Type;
		if (!bMemory && (!Byte(Type) || Type != 0x70))
		{
			return false;
		}
		// Only wasm32 unshared limits with optional maximum are accepted.
		const uint32 Limit = bMemory ? MaxPages : MaxElements;
		uint32 Flags, Initial, Maximum;
		return Leb(Flags) && Flags <= 1 && Leb(Initial) && Initial <= Limit &&
		       (!Flags || (Leb(Maximum) && Maximum >= Initial && Maximum <= Limit)) && Bytes.IsEmpty();
	}
};

bool ReadCallbacks(FReader& Reader, FImplementation& Implementation)
{
	uint32 Count;
	const auto& Published = Implementation.Class.Callbacks;
	if (!Reader.Word(Count) || Count != static_cast<uint32>(Published.Num()) || Count > MaxBindings)
	{
		return false;
	}
	TSet<int32> Used;
	for (uint32 Index = 0; Index < Count; ++Index)
	{
		auto& Callback = Implementation.Callbacks.AddDefaulted_GetRef();
		auto& Entry = Callback.Binding;
		uint32 Priority;
		if (!Reader.Name(Entry.OperationId) || !Reader.Name(Entry.SignatureId) || !Reader.Name(Entry.Stage) ||
		    !Reader.Word(Callback.Width) || Callback.Width >= Protocol::MaxBytes || !Reader.Word(Callback.Operations) ||
		    Callback.Operations > 31 || !Reader.Word(Priority) || !Reader.Names(Callback.Before) ||
		    !Reader.Names(Callback.After))
		{
			return false;
		}
		Callback.Priority = static_cast<int32>(Priority);
		const int32 Match = Published.IndexOfByPredicate([&](const auto& Item) { return Matches(Entry, Item); });
		const bool bLifecycle = Entry.Stage.Equals(TEXT("Lifecycle"), ESearchCase::CaseSensitive);
		const bool bEvent = Entry.Stage.Equals(TEXT("Event"), ESearchCase::CaseSensitive);
		const bool bOn = Entry.Stage.Equals(TEXT("On"), ESearchCase::CaseSensitive);
		if (Match == INDEX_NONE || Used.Contains(Match) || bLifecycle != (Callback.Width == 0) ||
		    (bLifecycle &&
		     !Entry.SignatureId.Equals(UTF8_TO_TCHAR(Protocol::LifecycleSignature), ESearchCase::CaseSensitive)) ||
		    ((bLifecycle || bEvent) && Callback.Operations != 0) || (bOn && Callback.Operations != 8) ||
		    (!bOn && (Callback.Operations & 8)) ||
		    (!bOn && !bLifecycle && !bEvent && !Entry.Stage.Equals(TEXT("Pre"), ESearchCase::CaseSensitive) &&
		     !Entry.Stage.Equals(TEXT("Post"), ESearchCase::CaseSensitive)))
		{
			return false;
		}
		Used.Add(Match);
	}
	return true;
}
} // namespace

bool ReadName(const uint8* Data, SIZE_T Length, FString& Out)
{
	if (!Data || Length == 0 || Length > 4096 || std::memchr(Data, 0, Length))
	{
		return false;
	}
	const FUTF8ToTCHAR Decoded(reinterpret_cast<const ANSICHAR*>(Data), static_cast<int32>(Length));
	const FTCHARToUTF8 Encoded(Decoded.Get(), Decoded.Length());
	if (static_cast<SIZE_T>(Encoded.Length()) != Length || FMemory::Memcmp(Encoded.Get(), Data, Length))
	{
		return false;
	}
	Out = FString(Decoded.Length(), Decoded.Get());
	return true;
}

bool Matches(const Env::FCallbackDesc& Left, const Env::FCallbackDesc& Right)
{
	return Left.OperationId.Equals(Right.OperationId, ESearchCase::CaseSensitive) &&
	       Left.SignatureId.Equals(Right.SignatureId, ESearchCase::CaseSensitive) &&
	       Left.Stage.Equals(Right.Stage, ESearchCase::CaseSensitive);
}

bool CheckModule(TConstArrayView<uint8> Bytes, FString& OutError)
{
	constexpr uint8 Header[]{0, 0x61, 0x73, 0x6d, 1, 0, 0, 0};
	if (Bytes.Num() < static_cast<int32>(sizeof(Header)) || Bytes.Num() > 32 * 1024 * 1024 ||
	    FMemory::Memcmp(Bytes.GetData(), Header, sizeof(Header)))
	{
		OutError = TEXT("ModWASM requires a bounded standard WASM binary.");
		return false;
	}
	FReader Reader{Bytes.RightChop(sizeof(Header))};
	bool bMemory = false;
	while (!Reader.Bytes.IsEmpty())
	{
		uint8 Id;
		uint32 Size;
		TConstArrayView<uint8> Section;
		if (!Reader.Byte(Id) || !Reader.Leb(Size) || !Reader.Read(Size, Section))
		{
			OutError = TEXT("Invalid WASM section length.");
			return false;
		}
		if (Id == 8)
		{
			OutError = TEXT("Implicit WASM start functions are forbidden.");
			return false;
		}
		if ((Id == 4 || Id == 5) && !FReader{Section}.Storage(Id == 5))
		{
			OutError = TEXT("Expected an unshared wasm32 memory and at most one bounded funcref table.");
			return false;
		}
		if (Id == 2 || Id == 3 || Id == 7)
		{
			uint32 Count;
			if (!FReader{Section}.Leb(Count) || Count > (Id == 2 ? MaxImports : (Id == 7 ? MaxClasses + 7 : 65536u)))
			{
				OutError = TEXT("WASM module exceeds declaration limits.");
				return false;
			}
		}
		bMemory |= Id == 5;
	}
	if (!bMemory)
	{
		OutError = TEXT("Missing WASM linear memory.");
		return false;
	}
	OutError.Reset();
	return true;
}

bool FProgram::Decode(TConstArrayView<uint8> Bytes, TConstArrayView<Env::FClassDesc> Classes, FString& OutError)
{
	APIs.Reset();
	Implementations.Reset();
	FProgram Pending;
	FReader Reader{Bytes};
	OutError = TEXT("Invalid WASM v1 operation table.");
	uint32 Version, Count;
	if (!Reader.Word(Version) || Version != Protocol::Version || !Reader.Word(Count) || Count > MaxBindings)
	{
		return false;
	}
	TSet<FString> Operations;
	for (uint32 Index = 0; Index < Count; ++Index)
	{
		auto& API = Pending.APIs.AddDefaulted_GetRef();
		if (!Reader.Name(API.Id) || !Reader.Name(API.Signature) || !Reader.Name(API.Shape) ||
		    Operations.Contains(API.Id) || API.Shape.Len() < 2 || API.Shape[0] != TEXT('o'))
		{
			return false;
		}
		for (int32 Field = 1; Field < API.Shape.Len(); ++Field)
		{
			const bool bResult = Field == API.Shape.Len() - 1;
			if (!FCString::Strchr(bResult ? TEXT("ob1248v") : TEXT("ob1248s"), API.Shape[Field]))
			{
				return false;
			}
		}
		Operations.Add(API.Id);
	}
	TMap<FString, const Env::FClassDesc*> Expected;
	for (const auto& Class : Classes)
	{
		if (Expected.Contains(Class.ClassId))
		{
			OutError = TEXT("Duplicate WASM class identity: ") + Class.ClassId;
			return false;
		}
		Expected.Add(Class.ClassId, &Class);
	}
	OutError = TEXT("WASM implementation count does not match the package.");
	if (!Reader.Word(Count) || !Count || Count > MaxClasses || Count != static_cast<uint32>(Expected.Num()))
	{
		return false;
	}
	for (uint32 Index = 0; Index < Count; ++Index)
	{
		FString Id, Parent, Entry;
		uint8 Persistent;
		OutError = TEXT("Malformed WASM implementation record.");
		if (!Reader.Name(Id) || !Reader.Name(Parent) || !Reader.Name(Entry) || !Reader.Byte(Persistent))
		{
			return false;
		}
		const auto* Approved = Expected.FindRef(Id);
		if (!Approved || !Approved->ClassId.Equals(Id, ESearchCase::CaseSensitive) ||
		    !Approved->ParentTypeId.Equals(Parent, ESearchCase::CaseSensitive) ||
		    !Approved->Entry.Equals(Entry, ESearchCase::CaseSensitive) ||
		    Persistent != uint8(Approved->Scope == Env::EScope::GameInstance))
		{
			OutError = TEXT("Unapproved WASM class, parent, scope or factory: ") + Id;
			return false;
		}
		Expected.Remove(Id);
		auto& Implementation = Pending.Implementations.AddDefaulted_GetRef();
		Implementation.Class = *Approved;
		// Match every guest method to the admitted class before the first factory may run.
		uint32 MethodCount = 0;
		for (const auto& Service : Approved->Services)
		{
			MethodCount += Service->Methods.Num();
		}
		uint32 Declared = 0;
		if (!Reader.Word(Declared) || Declared != MethodCount)
		{
			OutError = TEXT("Wasm service method count mismatch: ") + Id;
			return false;
		}
		TSet<FString> SeenMethods;
		for (uint32 MethodIndex = 0; MethodIndex < Declared; ++MethodIndex)
		{
			FString Name, Method, Signature;
			if (!Reader.Name(Name) || !Reader.Name(Method) || !Reader.Name(Signature))
			{
				return false;
			}
			const auto* Service = Approved->Services.FindByPredicate(
			    [&](const auto& Item) { return Item->Name.Equals(Name, ESearchCase::CaseSensitive); });
			const auto* Function = Service ? (*Service)->FindMethod(Method) : nullptr;
			const FString Key = Name + TEXT("/") + Method;
			if (!Function || !Function->Signature.Equals(Signature, ESearchCase::CaseSensitive) ||
			    SeenMethods.Contains(Key))
			{
				OutError = TEXT("Unapproved Wasm service method: ") + Key;
				return false;
			}
			SeenMethods.Add(Key);
		}
		if (!ReadCallbacks(Reader, Implementation))
		{
			OutError = TEXT("WASM callbacks do not match the published implementation: ") + Id;
			return false;
		}
	}
	if (!Reader.Bytes.IsEmpty())
	{
		OutError = TEXT("Trailing data in WASM implementation description.");
		return false;
	}
	*this = MoveTemp(Pending);
	OutError.Reset();
	return true;
}
} // namespace Mod::Wasm
