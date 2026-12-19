// Copyright (c) 2026 Nelaric Contributors
// Canonical service declarations and bounded value projections shared with DevelopmentEditor.
#include "ModServiceContract.h"

#include "Containers/StringConv.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonSerializer.h"
#include <cstring>

namespace Mod::Env::Contract
{
namespace
{
using FArray = TArray<TSharedPtr<FJsonValue>>;
constexpr int32 MaxDepth = 16;
constexpr int32 MaxFields = 128;
constexpr int32 MaxValues = 4096;

bool LocalName(const FString& Name)
{
	if (Name.IsEmpty() || Name.Len() > 96 || FChar::IsDigit(Name[0]) || Name == TEXT("None"))
	{
		return false;
	}
	for (TCHAR C : Name)
	{
		if (!(C == '_' || (C >= 'A' && C <= 'Z') || (C >= 'a' && C <= 'z') || (C >= '0' && C <= '9')))
		{
			return false;
		}
	}
	return true;
}

bool IsDigestText(const FString& Text)
{
	if (Text.Len() != 64)
	{
		return false;
	}
	for (TCHAR C : Text)
	{
		if (!(C >= 'a' && C <= 'f') && !(C >= '0' && C <= '9'))
		{
			return false;
		}
	}
	return true;
}

bool QualifiedName(const FString& Name)
{
	FString Guid, Local;
	FGuid Parsed;
	return Name.Split(TEXT("."), &Guid, &Local) && FGuid::ParseExact(Guid, EGuidFormats::Digits, Parsed) &&
	       Parsed.IsValid() && Guid.Equals(Parsed.ToString(EGuidFormats::DigitsLower), ESearchCase::CaseSensitive) &&
	       LocalName(Local);
}

int32 Width(const FString& Type)
{
	static const struct
	{
		const TCHAR* Name;
		int32 Size;
	} Numbers[] = {{TEXT("bool"), 1},   {TEXT("int8"), 1},   {TEXT("uint8"), 1},  {TEXT("int16"), 2},
	               {TEXT("uint16"), 2}, {TEXT("int32"), 4},  {TEXT("uint32"), 4}, {TEXT("float"), 4},
	               {TEXT("int64"), 8},  {TEXT("uint64"), 8}, {TEXT("double"), 8}};
	for (const auto& Number : Numbers)
	{
		if (Type.Equals(Number.Name, ESearchCase::CaseSensitive))
		{
			return Number.Size;
		}
	}
	return 0;
}

bool KnownType(const FServiceDesc& Service, const FString& Type, int32 Depth, int32& Budget, bool bBorrow)
{
	if (--Budget < 0 || Depth > MaxDepth)
	{
		return false;
	}
	if (Width(Type) || Type.Equals(TEXT("string"), ESearchCase::CaseSensitive))
	{
		return true;
	}
	if (Type.StartsWith(TEXT("object:"), ESearchCase::CaseSensitive))
	{
		return bBorrow && Type.Len() > 7 && Type.Len() < NAME_SIZE && !Type.Contains(TEXT("\n")) &&
		       !Type.Contains(TEXT("|")) && FCString::Strlen(*Type) == Type.Len();
	}
	const auto* Declared = Service.FindType(Type);
	if (!Declared)
	{
		return false;
	}
	for (const auto& Field : Declared->Fields)
	{
		if (!KnownType(Service, Field.Type, Depth + 1, Budget, bBorrow))
		{
			return false;
		}
	}
	return true;
}

bool AppendFields(const TArray<FFieldDesc>& Fields, FString& Text)
{
	if (Fields.Num() > MaxFields)
	{
		return false;
	}
	TSet<FString> Names;
	for (const auto& Field : Fields)
	{
		if (!LocalName(Field.Name) || Names.Contains(Field.Name) || Field.Type.IsEmpty() ||
		    Field.Type.Len() >= NAME_SIZE)
		{
			return false;
		}
		Names.Add(Field.Name);
		Text += TEXT("|") + Field.Name + TEXT("=") + Field.Type;
	}
	return true;
}

bool ReadFields(const FJsonObject& Owner, const TCHAR* Key, TArray<FFieldDesc>& Out)
{
	const FArray* Fields = nullptr;
	if (!Owner.TryGetArrayField(Key, Fields) || Fields->Num() > MaxFields)
	{
		return false;
	}
	for (const auto& Value : *Fields)
	{
		const TSharedPtr<FJsonObject>* Field = nullptr;
		FFieldDesc Item;
		if (!Value || !Value->TryGetObject(Field) || !*Field || (*Field)->Values.Num() != 2 ||
		    !(*Field)->TryGetStringField(TEXT("name"), Item.Name) ||
		    !(*Field)->TryGetStringField(TEXT("type"), Item.Type))
		{
			return false;
		}
		Out.Add(MoveTemp(Item));
	}
	return true;
}

FArray WriteFields(TConstArrayView<FFieldDesc> Fields)
{
	FArray Values;
	for (const auto& Item : Fields)
	{
		auto Field = MakeShared<FJsonObject>();
		Field->SetStringField(TEXT("name"), Item.Name);
		Field->SetStringField(TEXT("type"), Item.Type);
		Values.Add(MakeShared<FJsonValueObject>(Field));
	}
	return Values;
}
} // namespace

bool Finalize(FServiceDesc& Service, FHash Digest, FString& Error)
{
	Error = TEXT("Invalid service interface: ") + Service.TypeId;
	if (Service.Name.IsEmpty() || Service.Name.Len() > 128 || Service.TypeId.IsEmpty() || Service.TypeId.Len() > 128 ||
	    Service.Methods.IsEmpty() || Service.Methods.Num() > 256 || Service.Types.Num() > MaxFields ||
	    Service.bGameInterface == QualifiedName(Service.TypeId))
	{
		return false;
	}
	Service.Types.Sort([](const auto& A, const auto& B) { return A.Id.Compare(B.Id, ESearchCase::CaseSensitive) < 0; });
	Service.Methods.Sort([](const auto& A, const auto& B)
	                     { return A.Name.Compare(B.Name, ESearchCase::CaseSensitive) < 0; });
	FString Schema = TEXT("umf.sdk.v1|") + Service.TypeId;
	TSet<FString> Ids;
	for (auto& Type : Service.Types)
	{
		if (!QualifiedName(Type.Id) || Ids.Contains(Type.Id) || Type.Fields.IsEmpty() == Type.Enumerators.IsEmpty() ||
		    Type.Enumerators.Num() > MaxFields)
		{
			return false;
		}
		Ids.Add(Type.Id);
		Schema += (Type.Fields.IsEmpty() ? TEXT("\nenum|") : TEXT("\nrecord|")) + Type.Id;
		if (!AppendFields(Type.Fields, Schema))
		{
			return false;
		}
		Type.Enumerators.KeySort([](const FString& A, const FString& B) { return A.Compare(B) < 0; });
		for (const auto& Pair : Type.Enumerators)
		{
			if (!LocalName(Pair.Key))
			{
				return false;
			}
			Schema += TEXT("|") + Pair.Key + TEXT("=") + LexToString(Pair.Value);
		}
	}
	int32 Budget = MaxValues;
	for (const auto& Type : Service.Types)
	{
		if (!KnownType(Service, Type.Id, 0, Budget, true))
		{
			return false;
		}
	}
	// Game signatures come from the compiled projection. Hash Mod-defined types here only.
	const FString Types = Service.bGameInterface ? Service.Signature : Digest(Schema);
	if (!IsDigestText(Types))
	{
		return false;
	}
	Ids.Reset();
	for (auto& Method : Service.Methods)
	{
		if (!LocalName(Method.Name) || Ids.Contains(Method.Name))
		{
			return false;
		}
		Ids.Add(Method.Name);
		if (!Service.bGameInterface)
		{
			const FString Expected = Service.TypeId + TEXT(".") + Method.Name;
			if (!Method.Id.IsEmpty() && !Method.Id.Equals(Expected, ESearchCase::CaseSensitive))
			{
				return false;
			}
			Method.Id = Expected;
		}
		if (Method.Id.IsEmpty() || Method.Id.Len() >= NAME_SIZE)
		{
			return false;
		}
		const bool bBorrow = !Service.bGameInstance && !Method.bAsync;
		FString Description = Types + TEXT("|") + Method.Id + (Method.bAsync ? TEXT("|async") : TEXT("|sync"));
		if (!AppendFields(Method.Inputs, Description))
		{
			return false;
		}
		for (const auto& Field : Method.Inputs)
		{
			if (!KnownType(Service, Field.Type, 0, Budget, bBorrow))
			{
				return false;
			}
		}
		if (!Method.Result.Equals(TEXT("void"), ESearchCase::CaseSensitive) &&
		    !KnownType(Service, Method.Result, 0, Budget, bBorrow))
		{
			return false;
		}
		// Game method IDs and hashes must match the compiled host table at admission.
		if (Service.bGameInterface)
		{
			if (!IsDigestText(Method.Signature) || Method.bAsync)
			{
				return false;
			}
			Schema += TEXT("\nexport|") + Method.Signature;
			continue;
		}
		const FString Signature = Digest(Description + TEXT("\nreturn|") + Method.Result);
		if (Signature.Len() != 64 ||
		    (!Method.Signature.IsEmpty() && !Method.Signature.Equals(Signature, ESearchCase::CaseSensitive)))
		{
			return false;
		}
		Method.Signature = Signature;
		Schema += TEXT("\nmethod|") + Signature;
	}
	// Game table identities are verified against the live catalog, never inferred from a package.
	if (!Service.bGameInterface)
	{
		const FString Signature = Digest(Schema);
		if (Signature.Len() != 64 ||
		    (!Service.Signature.IsEmpty() && !Service.Signature.Equals(Signature, ESearchCase::CaseSensitive)))
		{
			return false;
		}
		Service.Signature = Signature;
	}
	Error.Reset();
	return IsDigestText(Service.Signature);
}

bool Read(const FJsonObject& Interface, FServiceDesc& Out, FHash Digest, FString& Error)
{
	Error = TEXT("Malformed service contract: ") + Out.Name;
	const FArray* Types = nullptr;
	const FArray* Methods = nullptr;
	if (Interface.Values.Num() != 3 || !Interface.TryGetBoolField(TEXT("game"), Out.bGameInterface) ||
	    !Interface.TryGetArrayField(TEXT("types"), Types) || Types->Num() > MaxFields ||
	    !Interface.TryGetArrayField(TEXT("methods"), Methods) || Methods->IsEmpty() || Methods->Num() > 256)
	{
		return false;
	}
	Out.Types.Reset();
	Out.Methods.Reset();
	for (const auto& Item : *Types)
	{
		const TSharedPtr<FJsonObject>* Type = nullptr;
		const TSharedPtr<FJsonObject>* Values = nullptr;
		auto& Entry = Out.Types.AddDefaulted_GetRef();
		if (!Item || !Item->TryGetObject(Type) || !*Type || (*Type)->Values.Num() != 3 ||
		    !(*Type)->TryGetStringField(TEXT("id"), Entry.Id) || !ReadFields(**Type, TEXT("fields"), Entry.Fields) ||
		    !(*Type)->TryGetObjectField(TEXT("values"), Values) || !*Values || (*Values)->Values.Num() > MaxFields)
		{
			return false;
		}
		for (const auto& Pair : (*Values)->Values)
		{
			FString Text;
			int64 Value;
			if (!Pair.Value || !Pair.Value->TryGetString(Text) || !LexTryParseString(Value, *Text) ||
			    LexToString(Value) != Text)
			{
				return false;
			}
			Entry.Enumerators.Add(FString(FStringView(Pair.Key)), Value);
		}
	}
	for (const auto& Item : *Methods)
	{
		const TSharedPtr<FJsonObject>* Definition = nullptr;
		auto& Method = Out.Methods.AddDefaulted_GetRef();
		if (!Item || !Item->TryGetObject(Definition) || !*Definition || (*Definition)->Values.Num() != 6 ||
		    !(*Definition)->TryGetStringField(TEXT("name"), Method.Name) ||
		    !(*Definition)->TryGetStringField(TEXT("id"), Method.Id) || Method.Id.IsEmpty() ||
		    !(*Definition)->TryGetStringField(TEXT("signature"), Method.Signature) || Method.Signature.Len() != 64 ||
		    !(*Definition)->TryGetStringField(TEXT("result"), Method.Result) ||
		    !(*Definition)->TryGetBoolField(TEXT("async"), Method.bAsync) ||
		    !ReadFields(**Definition, TEXT("inputs"), Method.Inputs))
		{
			return false;
		}
	}
	return Finalize(Out, Digest, Error);
}

bool ReadCatalog(const FJsonObject& Source, FGameCatalog& Out, FString& Error)
{
	Out = {};
	Error = TEXT("Invalid SDK v1 operation catalog.");
	double Version = 0;
	const FArray *Types = nullptr, *Operations = nullptr, *Channels = nullptr, *Services = nullptr;
	if (!Source.TryGetNumberField(TEXT("version"), Version) || Version != 1 ||
	    !Source.TryGetArrayField(TEXT("types"), Types) || !Source.TryGetArrayField(TEXT("operations"), Operations) ||
	    !Source.TryGetArrayField(TEXT("channels"), Channels) || !Source.TryGetArrayField(TEXT("services"), Services))
	{
		return false;
	}
	for (const auto& Value : *Types)
	{
		const auto& Type = Value->AsObject();
		if (!Type || !Type->TryGetStringField(TEXT("id"), Out.Types.AddDefaulted_GetRef()))
		{
			return false;
		}
		FString Name, Base;
		if (Type->TryGetStringField(TEXT("nativeClass"), Name))
		{
			Out.ClassNames.Add(Out.Types.Last(), Name);
			if (Type->TryGetStringField(TEXT("nativeBaseClass"), Base))
			{
				Out.BaseNames.Add(Name, Base);
			}
		}
	}
	for (const auto& Value : *Operations)
	{
		const auto& Entry = Value->AsObject();
		FGameOperation Operation;
		auto& Method = Operation.Method;
		const TSharedPtr<FJsonObject>* Definition = nullptr;
		if (!Entry || !Entry->TryGetStringField(TEXT("target"), Operation.TargetType) ||
		    !Entry->TryGetStringField(TEXT("scope"), Operation.Scope) ||
		    !Entry->TryGetStringField(TEXT("stage"), Operation.Stage) || Operation.Stage != TEXT("API") ||
		    !Entry->TryGetStringArrayField(TEXT("permissions"), Operation.Permissions) ||
		    !Entry->TryGetObjectField(TEXT("method"), Definition) || !*Definition ||
		    !(*Definition)->TryGetStringField(TEXT("id"), Method.Id) || Out.Operations.Contains(Method.Id) ||
		    !(*Definition)->TryGetStringField(TEXT("name"), Method.Name) ||
		    !(*Definition)->TryGetStringField(TEXT("signature"), Method.Signature) ||
		    !(*Definition)->TryGetStringField(TEXT("result"), Method.Result) ||
		    !ReadFields(**Definition, TEXT("inputs"), Method.Inputs))
		{
			return false;
		}
		const FString Key = Method.Id;
		Out.Operations.Add(Key, MoveTemp(Operation));
	}
	for (const auto& Value : *Channels)
	{
		const auto& Entry = Value->AsObject();
		FChannelDesc Item;
		if (!Entry || !Entry->TryGetStringField(TEXT("id"), Item.Id) || Out.Channels.Contains(Item.Id) ||
		    !Entry->TryGetStringField(TEXT("signatureHash"), Item.Signature) ||
		    !Entry->TryGetStringField(TEXT("inputType"), Item.InputType))
		{
			return false;
		}
		Entry->TryGetStringField(TEXT("sourceTypeId"), Item.SourceType);
		Entry->TryGetStringField(TEXT("nativeMember"), Item.Member);
		// Public operation mask, shared by the standalone editor and the game (EOperation).
		uint32 Actions = 0;
		Entry->TryGetNumberField(TEXT("operations"), Actions);
		Item.bWrap = (Actions & (1u << 3)) != 0;
		Item.bModifyResult = (Actions & (1u << 2)) != 0;
		FString Owner;
		if (!Item.SourceType.IsEmpty() && Entry->TryGetStringField(TEXT("nativeClass"), Owner))
		{
			Out.ClassNames.FindOrAdd(Item.SourceType, Owner);
		}
		const TSharedPtr<FJsonObject>* Layout = nullptr;
		if (Entry->TryGetObjectField(TEXT("payload"), Layout) && *Layout)
		{
			FJsonSerializer::Serialize((*Layout).ToSharedRef(), TJsonWriterFactory<>::Create(&Item.Payload));
		}
		if (Entry->GetStringField(TEXT("kind")) == TEXT("Event"))
		{
			Item.Stages.Add(TEXT("Event"));
		}
		else
		{
			for (const TCHAR* Stage : {TEXT("Pre"), TEXT("On"), TEXT("Post")})
			{
				bool bEnabled = false;
				if (Entry->TryGetBoolField(FString(Stage).ToLower(), bEnabled) && bEnabled)
				{
					Item.Stages.Add(Stage);
				}
			}
		}
		const FString Id = Item.Id;
		Out.Channels.Add(Id, MoveTemp(Item));
	}
	for (const auto& Value : *Services)
	{
		const auto& Entry = Value->AsObject();
		FServiceDesc Service;
		const TSharedPtr<FJsonObject>* Interface = nullptr;
		if (!Entry || !Entry->TryGetStringField(TEXT("id"), Service.Name) ||
		    !Entry->TryGetStringField(TEXT("typeId"), Service.TypeId) || Out.Services.Contains(Service.TypeId) ||
		    !Entry->TryGetStringField(TEXT("signature"), Service.Signature) ||
		    !Entry->TryGetObjectField(TEXT("interface"), Interface) || !*Interface ||
		    !Read(**Interface, Service, [](const FString&) { return FString(); }, Error) || !Service.bGameInterface)
		{
			return false;
		}
		const FString Id = Service.TypeId;
		Out.Services.Add(Id, MoveTemp(Service));
	}
	Error.Reset();
	return true;
}

bool MatchesGame(const FGameCatalog& Catalog, const FServiceDesc& Interface)
{
	const auto* Published = Catalog.Services.Find(Interface.TypeId);
	if (!Published || !Interface.bGameInterface || Interface.bGameInstance || !Interface.Types.IsEmpty() ||
	    Published->Methods.Num() != Interface.Methods.Num() ||
	    !Published->Signature.Equals(Interface.Signature, ESearchCase::CaseSensitive))
	{
		return false;
	}
	for (const auto& Method : Interface.Methods)
	{
		const auto* Expected = Published->FindMethod(Method.Name);
		if (!Expected || Method.bAsync || !Method.Id.Equals(Expected->Id, ESearchCase::CaseSensitive) ||
		    !Method.Signature.Equals(Expected->Signature, ESearchCase::CaseSensitive) ||
		    !Method.Result.Equals(Expected->Result, ESearchCase::CaseSensitive) ||
		    Method.Inputs.Num() != Expected->Inputs.Num())
		{
			return false;
		}
		for (int32 Index = 0; Index < Method.Inputs.Num(); ++Index)
		{
			if (!Method.Inputs[Index].Type.Equals(Expected->Inputs[Index].Type, ESearchCase::CaseSensitive) ||
			    !Method.Inputs[Index].Name.Equals(Expected->Inputs[Index].Name, ESearchCase::CaseSensitive))
			{
				return false;
			}
		}
	}
	return true;
}

TSharedRef<FJsonObject> Write(const FServiceDesc& Service)
{
	auto Interface = MakeShared<FJsonObject>();
	Interface->SetBoolField(TEXT("game"), Service.bGameInterface);
	FArray Types, Methods;
	for (const auto& Type : Service.Types)
	{
		auto Item = MakeShared<FJsonObject>();
		Item->SetStringField(TEXT("id"), Type.Id);
		Item->SetArrayField(TEXT("fields"), WriteFields(Type.Fields));
		auto Values = MakeShared<FJsonObject>();
		for (const auto& Pair : Type.Enumerators)
		{
			Values->SetStringField(Pair.Key, LexToString(Pair.Value));
		}
		Item->SetObjectField(TEXT("values"), Values);
		Types.Add(MakeShared<FJsonValueObject>(Item));
	}
	for (const auto& Method : Service.Methods)
	{
		auto Item = MakeShared<FJsonObject>();
		Item->SetStringField(TEXT("name"), Method.Name);
		Item->SetStringField(TEXT("id"), Method.Id);
		Item->SetStringField(TEXT("signature"), Method.Signature);
		Item->SetStringField(TEXT("result"), Method.Result);
		Item->SetBoolField(TEXT("async"), Method.bAsync);
		Item->SetArrayField(TEXT("inputs"), WriteFields(Method.Inputs));
		Methods.Add(MakeShared<FJsonValueObject>(Item));
	}
	Interface->SetArrayField(TEXT("types"), Types);
	Interface->SetArrayField(TEXT("methods"), Methods);
	return Interface;
}

bool Project(const FServiceDesc& Service, const FOperationDesc& Method, bool bResult, TArray<uint8>& Bytes,
             TFunctionRef<bool(const FString&, uint64&)> Borrow)
{
	if (Bytes.Num() > 1024 * 1024)
	{
		return false;
	}
	int32 Offset = 0;
	int32 Remaining = MaxValues;
	auto Visit = [&](auto& Self, const FString& Type, int32 Depth) -> bool
	{
		if (--Remaining < 0 || Depth > MaxDepth)
		{
			return false;
		}
		if (const auto* Declared = Service.FindType(Type))
		{
			if (!Declared->Enumerators.IsEmpty())
			{
				if (Bytes.Num() - Offset < 8)
				{
					return false;
				}
				int64 Value;
				FMemory::Memcpy(&Value, Bytes.GetData() + Offset, 8);
				Offset += 8;
				return Declared->Enumerators.FindKey(Value) != nullptr;
			}
			for (const auto& Field : Declared->Fields)
			{
				if (!Self(Self, Field.Type, Depth + 1))
				{
					return false;
				}
			}
			return true;
		}
		const bool bObject = Type.StartsWith(TEXT("object:"), ESearchCase::CaseSensitive);
		const bool bText = Type.Equals(TEXT("string"), ESearchCase::CaseSensitive);
		const int32 Size = bObject ? 8 : bText ? 4 : Width(Type);
		if (!Size || Bytes.Num() - Offset < Size)
		{
			return false;
		}
		uint8* Field = Bytes.GetData() + Offset;
		Offset += Size;
		if (bObject)
		{
			uint64 Token;
			FMemory::Memcpy(&Token, Field, 8);
			if (Method.bAsync || Service.bGameInstance || !Borrow(Type.RightChop(7), Token))
			{
				return false;
			}
			FMemory::Memcpy(Field, &Token, 8);
		}
		else if (bText)
		{
			uint32 Length;
			FMemory::Memcpy(&Length, Field, 4);
			if (Length > 4096 || Length > uint32(Bytes.Num() - Offset))
			{
				return false;
			}
			if (Length)
			{
				const auto* Start = Bytes.GetData() + Offset;
				const FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(Start), Length);
				const FTCHARToUTF8 Encoded(Text.Get(), Text.Length());
				if (uint32(Encoded.Length()) != Length || std::memchr(Start, 0, Length) ||
				    FMemory::Memcmp(Start, Encoded.Get(), Length))
				{
					return false;
				}
				Offset += int32(Length);
			}
		}
		else if (Type == TEXT("float"))
		{
			float Value;
			FMemory::Memcpy(&Value, Field, 4);
			return FMath::IsFinite(Value);
		}
		else if (Type == TEXT("double"))
		{
			double Value;
			FMemory::Memcpy(&Value, Field, 8);
			return FMath::IsFinite(Value);
		}
		return Type != TEXT("bool") || *Field <= 1;
	};
	if (bResult)
	{
		return Method.Result == TEXT("void") ? Bytes.IsEmpty()
		                                     : Visit(Visit, Method.Result, 0) && Offset == Bytes.Num();
	}
	for (const auto& Field : Method.Inputs)
	{
		if (!Visit(Visit, Field.Type, 0))
		{
			return false;
		}
	}
	return Offset == Bytes.Num();
}
} // namespace Mod::Env::Contract
