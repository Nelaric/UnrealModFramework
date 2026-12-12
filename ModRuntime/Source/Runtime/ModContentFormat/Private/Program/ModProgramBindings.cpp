// Copyright (c) 2026 Nelaric Contributors
/** @file ModProgramBindings.cpp
 * @brief Resolves external script operands using the SDK reflection snapshot.
 */
#include "ModProgramBindings.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/Parse.h"
#include "ModPortableProgram.h"
#include "UObject/ObjectMacros.h"
#include "UObject/Script.h"

namespace ModContent::Program
{
namespace
{
constexpr int32 MaxOwnerDepth = 128;
constexpr int32 MaxSchemaFields = 65535;

bool ParseFlags(const FString& Text, uint64& Out)
{
	if (Text.Len() != 16)
	{
		return false;
	}
	Out = 0;
	for (TCHAR Digit : Text)
	{
		if (!FChar::IsHexDigit(Digit))
		{
			return false;
		}
		Out = (Out << 4) | FParse::HexDigit(Digit);
	}
	return true;
}

FString FieldName(const FPortablePackage& Package, const FSymbol& Symbol)
{
	const FString& Name = Package.Names[Symbol.Index];
	if (!Symbol.Number)
	{
		return Name;
	}
	// Internal numbers are one larger than their textual suffix.
	return Name + TEXT("_") + FString::FromInt(Symbol.Number - 1);
}

// The schema stores a canonical type expression, never FField addresses.
// Resolve a nested property only through an actual container argument.
bool FollowContainer(FStringView& Type, const FString& Child)
{
	int32 Start;
	if (!Type.FindChar(TEXT('('), Start) || !Type.EndsWith(TEXT(")")))
	{
		return false;
	}
	const FStringView Container = Type.Left(Start);
	Type = Type.Mid(Start + 1, Type.Len() - Start - 2);
	if (Container != TEXT("MapProperty"))
	{
		return !Type.IsEmpty() && (Container == TEXT("ArrayProperty") || Container == TEXT("SetProperty") ||
		                           Container == TEXT("OptionalProperty"));
	}
	int32 Depth = 0;
	for (int32 I = 0; I < Type.Len(); ++I)
	{
		if (Type[I] == '(')
		{
			++Depth;
		}
		else if (Type[I] == ')')
		{
			if (Depth == 0)
			{
				return false;
			}
			--Depth;
		}
		else if (!Depth && Type[I] == ',')
		{
			Type = (Child.EndsWith(TEXT("_Key")) || Child == TEXT("Key")) ? Type.Left(I) : Type.RightChop(I + 1);
			return !Type.IsEmpty();
		}
	}
	return false;
}
} // namespace

FBindings::FBindings(const FPortablePackage& Source, const FJsonObject& Reflection)
    : Package(Source), Schemas(Reflection)
{
}

bool FBindings::ImportPath(int32 Reference, FString& Out) const
{
	TArray<int32, TInlineAllocator<8>> Chain;
	int32 Length = 0;
	for (int32 Ref = Reference; Ref; Ref = Package.Imports[-Ref - 1].Outer)
	{
		if (Ref >= 0 || Ref < -Package.Imports.Num() || Chain.Num() >= MaxOwnerDepth)
		{
			return false;
		}
		Length += Package.Imports[-Ref - 1].ObjectName.Len() + (Chain.IsEmpty() ? 0 : 1);
		if (Length > 4096)
		{
			return false;
		}
		Chain.Add(-Ref - 1);
	}
	if (Chain.Num() < 2)
	{
		return false;
	}
	Out.Reset(Length);
	for (int32 I = 0; I < Chain.Num(); ++I)
	{
		if (I)
		{
			Out.AppendChar(I == 2 ? TEXT(':') : TEXT('.'));
		}
		Out.Append(Package.Imports[Chain.Last(I)].ObjectName);
	}
	return true;
}

const FBindings::FSchema* FBindings::ReadSchema(const FString& Path)
{
	if (const FSchema* Existing = Types.Find(Path))
	{
		return Existing;
	}
	const TSharedPtr<FJsonObject>* Record = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* Properties = nullptr;
	FSchema Schema;
	if (!Schemas.TryGetObjectField(Path, Record) || !*Record ||
	    !(*Record)->TryGetStringField(TEXT("kind"), Schema.Kind) ||
	    (Schema.Kind != TEXT("Class") && Schema.Kind != TEXT("Function") && Schema.Kind != TEXT("Struct")) ||
	    !(*Record)->TryGetArrayField(TEXT("properties"), Properties) || Properties->Num() > MaxSchemaFields ||
	    ((*Record)->HasField(TEXT("super")) && !(*Record)->TryGetStringField(TEXT("super"), Schema.Super)) ||
	    Schema.Super.Len() > 4096 ||
	    (Schema.Kind == TEXT("Function") && !(*Record)->TryGetNumberField(TEXT("functionFlags"), Schema.Flags)))
	{
		return nullptr;
	}
	for (const auto& Value : *Properties)
	{
		const TSharedPtr<FJsonObject>* Field = nullptr;
		FPropertyInfo Info;
		FString Name, Flags;
		if (!Value || !Value->TryGetObject(Field) || !*Field || !(*Field)->TryGetStringField(TEXT("name"), Name) ||
		    Name.IsEmpty() || Name.Len() >= NAME_SIZE || !(*Field)->TryGetStringField(TEXT("type"), Info.Type) ||
		    Info.Type.IsEmpty() || Info.Type.Len() > 4096 || !(*Field)->TryGetStringField(TEXT("flags"), Flags) ||
		    !ParseFlags(Flags, Info.Flags) || !(*Field)->TryGetNumberField(TEXT("dim"), Info.Dimension) ||
		    Info.Dimension <= 0 || Info.Dimension > MaxSchemaFields)
		{
			return nullptr;
		}
		Name.ToLowerInline();
		if (Schema.Fields.Contains(Name))
		{
			return nullptr;
		}
		Schema.Fields.Add(MoveTemp(Name), MoveTemp(Info));
	}
	return &Types.Add(Path, MoveTemp(Schema));
}

bool FBindings::Field(int32 Owner, TConstArrayView<FSymbol> Path, bool RequireBool)
{
	FString Current;
	if (Path.IsEmpty() || !ImportPath(Owner, Current))
	{
		return false;
	}
	// Asset owners are checked by the content graph and host asset catalog.
	// Only native owners have a matching runtime reflection schema here.
	if (!Current.StartsWith(TEXT("/Script/"), ESearchCase::CaseSensitive))
	{
		return true;
	}
	const FString Root = FieldName(Package, Path.Last()).ToLower();
	for (int32 Depth = 0; !Current.IsEmpty() && Depth < MaxOwnerDepth; ++Depth)
	{
		const FSchema* Schema = ReadSchema(Current);
		if (!Schema)
		{
			return false;
		}
		if (const FPropertyInfo* Info = Schema->Fields.Find(Root))
		{
			FStringView Type(Info->Type);
			for (int32 I = Path.Num() - 2; I >= 0; --I)
			{
				if (!FollowContainer(Type, FieldName(Package, Path[I])))
				{
					return false;
				}
			}
			return !RequireBool || Type == TEXT("BoolProperty");
		}
		Current = Schema->Super;
	}
	return false;
}

bool FBindings::Parameters(int32 Target, uint8 Op, int32& Out)
{
	FString Path;
	if (!ImportPath(Target, Path))
	{
		return false;
	}
	Out = INDEX_NONE;
	if (!Path.StartsWith(TEXT("/Script/"), ESearchCase::CaseSensitive))
	{
		return Op != EX_CallMath;
	}
	const FSchema* Schema = ReadSchema(Path);
	if (!Schema || Schema->Kind != TEXT("Function") || (Schema->Flags & FUNC_EditorOnly))
	{
		return false;
	}
	const uint32 Flags = Schema->Flags;
	const uint32 Remote =
	    FUNC_NetFuncFlags | FUNC_BlueprintAuthorityOnly | FUNC_BlueprintCosmetic | FUNC_NetRequest | FUNC_NetResponse;
	const uint32 Math = FUNC_Native | FUNC_Static | FUNC_Final;
	if ((Op == EX_CallMath && ((Flags & Math) != Math || (Flags & Remote))) ||
	    (Op == EX_LocalFinalFunction && (Flags & (Remote | FUNC_Native))) ||
	    ((Op == EX_CallMulticastDelegate) != ((Flags & FUNC_MulticastDelegate) != 0)))
	{
		return false;
	}
	Out = 0;
	for (const auto& Pair : Schema->Fields)
	{
		if ((Pair.Value.Flags & CPF_Parm) && !(Pair.Value.Flags & CPF_ReturnParm))
		{
			++Out;
		}
	}
	return Out <= MAX_uint8;
}

bool FBindings::Members(int32 Target, int32& Out)
{
	FString Path;
	if (!ImportPath(Target, Path))
	{
		return false;
	}
	if (!Path.StartsWith(TEXT("/Script/"), ESearchCase::CaseSensitive))
	{
		Out = INDEX_NONE;
		return true;
	}
	Out = 0;
	for (int32 Depth = 0; !Path.IsEmpty(); ++Depth)
	{
		const FSchema* Schema = ReadSchema(Path);
		if (Depth >= MaxOwnerDepth || !Schema || Schema->Kind != TEXT("Struct"))
		{
			return false;
		}
		for (const auto& Pair : Schema->Fields)
		{
			const FPropertyInfo& Property = Pair.Value;
			if (!(Property.Flags & (CPF_Transient | CPF_EditorOnly)))
			{
				if (Property.Dimension > MaxSchemaFields - Out)
				{
					return false;
				}
				Out += Property.Dimension;
			}
		}
		Path = Schema->Super;
	}
	return true;
}
} // namespace ModContent::Program

namespace ModContent
{
bool ValidateProgramBindings(const FPortableContent& Content, const FJsonObject& Contract, FString& Error)
{
	const TSharedPtr<FJsonObject>* Schemas = nullptr;
	FString Format, DigestValue;
	double Version = 0;
	if (!Contract.TryGetStringField(TEXT("format"), Format) || Format != TEXT("UMF.HostContentContract") ||
	    !Contract.TryGetNumberField(TEXT("schemaVersion"), Version) || Version != 1 ||
	    !Contract.TryGetStringField(TEXT("hostContentDigest"), DigestValue) ||
	    !DigestValue.Equals(Content.ContractDigest, ESearchCase::CaseSensitive) ||
	    !Contract.TryGetObjectField(TEXT("reflectionSchemas"), Schemas) || !*Schemas)
	{
		Error = TEXT("Incompatible host reflection contract for portable program bindings.");
		return false;
	}
	// The earlier graph pass has no host snapshot. Repeat instruction
	// traversal only for SDK binding, with authenticated native signatures.
	for (const FPortablePackage& Package : Content.Packages)
	{
		Program::FDeclarations Declarations;
		Program::FBindings Bindings(Package, **Schemas);
		if (!Program::ReadDeclarations(Package, Declarations, Error) ||
		    !Program::CheckInstructions(Package, Declarations, Error, &Bindings))
		{
			return false;
		}
	}
	return true;
}
} // namespace ModContent
