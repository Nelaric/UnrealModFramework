// Copyright (c) 2026 Nelaric Contributors
/** @file ModProgramValidator.cpp
 * @brief Checks serialized expressions and their expanded VM addresses.
 */
#include "ModProgramValidator.h"

#include "Program/ModProgramBindings.h"
#include "Program/ModProgramData.h"
#include "UObject/FortniteMainBranchObjectVersion.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ReleaseObjectVersion.h"
#include "UObject/Script.h"

namespace ModContent::Program
{
namespace
{
static_assert(sizeof(CodeSkipSizeType) == 4 && sizeof(FScriptName) == 12 && sizeof(ScriptPointerType) == 8);

/// Static branch or direct event stub, resolved after all bodies are read.
struct FTransfer
{
	int32 Function;
	int32 Address;
};

/// An expression may be evaluated for side effects, a value or an address.
enum class EUse : uint8
{
	/// Top-level instruction, including control flow.
	Statement,
	/// An expression that runs with a null result.
	Effect,
	/// A nested expression writing to the caller's value.
	Value,
	/// A nested expression referring to a live variable.
	Location
};

/// Captures the nullable field paths used by context and assignment.
enum class EFieldUse : uint8
{
	/// A non-null field of any compatible UStruct.
	Required,
	/// An optional l-value or r-value descriptor.
	Optional,
	/// A slot in the current stack frame.
	Local,
	/// An output parameter in the current stack frame.
	Output,
	/// Return property of the current function.
	Return,
	/// EntryPoint argument of the generated event graph function.
	EventEntry,
	/// A field in this class's persistent event frame.
	Persistent,
	/// Field of a class or class default object.
	Instance,
	/// A field of a script struct.
	Member,
	/// Bitfield constant.
	Bit
};

bool HasFieldPathSchema(const FPortablePackage& Package)
{
	for (const FPortableVersion& Version : Package.CustomVersions)
	{
		if ((Version.Key == FFortniteMainBranchObjectVersion::GUID &&
		     Version.Version >= FFortniteMainBranchObjectVersion::FFieldPathOwnerSerialization) ||
		    (Version.Key == FReleaseObjectVersion::GUID &&
		     Version.Version >= FReleaseObjectVersion::FFieldPathOwnerSerialization))
		{
			return true;
		}
	}
	return false;
}

bool IsGraph(const FPortablePackage& Package, int32 Function)
{
	return Function > 0 && Package.Exports[Function - 1].ObjectName.StartsWith(TEXT("ExecuteUbergraph_"));
}

// Nested properties are stored outermost last, like a UE field path.
const FFieldInfo* FindField(const FDeclaration& Owner, TConstArrayView<FSymbol> Path)
{
	const int32* Root = Owner.Roots.Find(Path.Last().Key());
	if (!Root)
	{
		return nullptr;
	}
	const FFieldInfo* Field = &Owner.Fields[*Root];
	for (int32 I = Path.Num() - 2; I >= 0; --I)
	{
		const int32 Inner = Field->Inner;
		const int32 MapValue = Field->MapValue;
		const uint64 Key = Path[I].Key();
		if (Inner != INDEX_NONE && Owner.Fields[Inner].Name.Key() == Key)
		{
			Field = &Owner.Fields[Inner];
		}
		else if (MapValue != INDEX_NONE && Owner.Fields[MapValue].Name.Key() == Key)
		{
			Field = &Owner.Fields[MapValue];
		}
		else
		{
			return nullptr;
		}
	}
	return Field;
}

/// Work and memory are bounded independently of attacker-supplied counts.
struct FPackageCode
{
	const FPortablePackage& Package;
	FDeclarations& Declarations;
	const bool bFieldPaths;
	FBindings* Bindings;
	TArray<FTransfer> Targets;
	int32 ExpressionsLeft = 4 * 1024 * 1024;

	bool Transfer(int32 Function, int32 Address)
	{
		if (Targets.Num() >= 1024 * 1024 || Address < 0)
		{
			return false;
		}
		Targets.Add({Function, Address});
		return true;
	}
};

/** @brief Tracks stored bytes and expanded VM offsets independently.
 * @details A branch must never land inside an expanded name or pointer.
 */
class FScriptReader
{
public:
	FScriptReader(FPackageCode& InCode, int32 InIndex, FDeclaration& InFunction)
	    : Code(InCode), Package(InCode.Package), Index(InIndex), Function(InFunction),
	      Reader(Package.Exports[Index - 1], Function.Begin, Function.End, Function.FirstFixup)
	{
	}

	bool Validate()
	{
		if (Function.EventGraph &&
		    (!IsGraph(Package, Function.EventGraph) ||
		     Package.Exports[Function.EventGraph - 1].Outer != Package.Exports[Index - 1].Outer ||
		     !Code.Transfer(Function.EventGraph, Function.Entry)))
		{
			return false;
		}
		if (!Function.VMSize)
		{
			return !Function.EventGraph;
		}
		Function.Statements.Init(false, Function.VMSize);
		int32 Last = INDEX_NONE;
		while (Reader.Peek() != EX_EndOfScript)
		{
			if (Address >= Function.VMSize)
			{
				return false;
			}
			Function.Statements[Address] = true;
			Last = Reader.Peek();
			if (!Expression(EUse::Statement))
			{
				return false;
			}
		}
		// The VM stops at Return. Executing EndOfScript is a fatal error.
		return Last == EX_Return && Byte(EX_EndOfScript) && Address == Function.VMSize && Reader.Tell() == Function.End;
	}

	int32 Offset() const
	{
		return Reader.Tell();
	}

private:
	bool Advance(int32 Count)
	{
		if (Count > Function.VMSize - Address)
		{
			return false;
		}
		Address += Count;
		return true;
	}

	template <typename T> bool Immediate(T& Value)
	{
		return Advance(sizeof(T)) && Reader.Read(Value);
	}

	bool Byte(uint8 Expected)
	{
		uint8 Value;
		return Immediate(Value) && Value == Expected;
	}

	bool Raw(int32 Length)
	{
		return Advance(Length) && Reader.Skip(Length);
	}

	bool ValidName(const FSymbol& Name) const
	{
		return Name.Number != 0 || Package.Names[Name.Index] != TEXT("None");
	}

	bool Symbol(FSymbol& Value)
	{
		return Advance(sizeof(FScriptName)) && Reader.Name(Value);
	}

	bool Object(int32& Reference)
	{
		return Advance(sizeof(ScriptPointerType)) && Reader.Object(Reference);
	}

	bool Field(EFieldUse Use)
	{
		int32 Count, Owner;
		if (!Code.bFieldPaths || !Advance(sizeof(ScriptPointerType)) || !Reader.Read(Count) || Count < 0 || Count > 32)
		{
			return false;
		}

		FSymbol Names[32];
		for (int32 I = 0; I < Count; ++I)
		{
			if (!Reader.Name(Names[I]) || !ValidName(Names[I]))
			{
				return false;
			}
		}
		if (!Reader.Object(Owner))
		{
			return false;
		}
		if (!Owner || !Count)
		{
			return Use == EFieldUse::Optional && !Owner && !Count;
		}

		const FStringView Type = ClassOf(Package, Owner);
		if (!(IsFunction(Type) || IsClass(Type) || IsStruct(Type)) || (Use == EFieldUse::Instance && !IsClass(Type)) ||
		    (Use == EFieldUse::Member && !IsStruct(Type)) ||
		    ((Use == EFieldUse::Local || Use == EFieldUse::Output || Use == EFieldUse::Return ||
		      Use == EFieldUse::EventEntry) &&
		     (Owner != Index || Count != 1)) ||
		    (Use == EFieldUse::Persistent &&
		     (!IsGraph(Package, Owner) || Package.Exports[Owner - 1].Outer != Package.Exports[Index - 1].Outer)))
		{
			return false;
		}
		// Only package-local fields have their declarations in this graph.
		// Host fields are resolved against the imported type's contract.
		if (Owner < 0)
		{
			return !Code.Bindings || Code.Bindings->Field(Owner, MakeArrayView(Names, Count), Use == EFieldUse::Bit);
		}
		const FDeclaration* Declaration = Code.Declarations.Find(Owner);
		const FFieldInfo* Info = Declaration ? FindField(*Declaration, MakeArrayView(Names, Count)) : nullptr;
		if (!Info)
		{
			return false;
		}
		switch (Use)
		{
		case EFieldUse::Return:
			return Function.ReturnParameter.IsSet() && Function.ReturnParameter.GetValue() == Info->Name.Key();
		case EFieldUse::EventEntry:
			return (Info->Flags & CPF_Parm) && !(Info->Flags & CPF_OutParm) && !Info->Name.Number &&
			       Package.Names[Info->Name.Index] == TEXT("EntryPoint") &&
			       Package.Names[Info->Type] == TEXT("IntProperty");
		case EFieldUse::Output:
			return (Info->Flags & CPF_OutParm) != 0;
		case EFieldUse::Local:
			return !(Info->Flags & CPF_OutParm);
		case EFieldUse::Bit:
			return Package.Names[Info->Type] == TEXT("BoolProperty");
		default:
			return true;
		}
	}

	template <typename T> bool StringData()
	{
		T Unit;
		do
		{
			if (!Immediate(Unit))
			{
				return false;
			}
		} while (Unit != 0);
		return true;
	}

	bool StringLiteral()
	{
		uint8 Op;
		return Immediate(Op) &&
		       ((Op == EX_StringConst && StringData<uint8>()) || (Op == EX_UnicodeStringConst && StringData<uint16>()));
	}

	bool TextLiteral()
	{
		uint8 Kind;
		if (!Immediate(Kind))
		{
			return false;
		}
		switch (static_cast<EBlueprintTextLiteralType>(Kind))
		{
		case EBlueprintTextLiteralType::Empty:
			return true;
		case EBlueprintTextLiteralType::InvariantText:
		case EBlueprintTextLiteralType::LiteralString:
			return StringLiteral();
		case EBlueprintTextLiteralType::LocalizedText:
			return StringLiteral() && StringLiteral() && StringLiteral();
		case EBlueprintTextLiteralType::StringTableEntry:
		{
			int32 Table;
			return Object(Table) && StringLiteral() && StringLiteral();
		}
		default:
			return false;
		}
	}

	bool Sequence(EExprToken Terminator, int32 Expected = INDEX_NONE)
	{
		int32 Count = 0;
		while (Reader.Peek() != Terminator)
		{
			if (Count == Expected || !Expression())
			{
				return false;
			}
			++Count;
		}
		return (Expected == INDEX_NONE || Count == Expected) && Byte(Terminator);
	}

	bool Elements(EExprToken Terminator, int32 Arity)
	{
		int32 Count;
		return Immediate(Count) && Count >= 0 && Count <= 65535 && Sequence(Terminator, Count * Arity);
	}

	bool StructInitializer()
	{
		int32 Struct, Size;
		if (!Object(Struct) || !IsStruct(ClassOf(Package, Struct)) || !Immediate(Size) || Size < 0 || Size > (1 << 24))
		{
			return false;
		}
		int32 Expected = 0;
		for (int32 BaseDepth = 0; Struct; ++BaseDepth)
		{
			if (BaseDepth >= 128)
			{
				return false;
			}
			if (Struct < 0)
			{
				int32 Inherited = INDEX_NONE;
				if (Code.Bindings && !Code.Bindings->Members(Struct, Inherited))
				{
					return false;
				}
				Expected = Inherited == INDEX_NONE ? INDEX_NONE : Expected + Inherited;
				break;
			}
			const FDeclaration* Local = Code.Declarations.Find(Struct);
			if (!Local || Local->Members > 65535 - Expected)
			{
				return false;
			}
			Expected += Local->Members;
			Struct = Package.Exports[Struct - 1].Super;
		}
		return Sequence(EX_EndStructConst, Expected);
	}

	bool Container(EExprToken Op)
	{
		switch (Op)
		{
		case EX_SetArray:
			return Expression(EUse::Location) && Sequence(EX_EndArray);
		case EX_SetSet:
			return Expression(EUse::Location) && Elements(EX_EndSet, 1);
		case EX_SetMap:
			return Expression(EUse::Location) && Elements(EX_EndMap, 2);
		case EX_SetConst:
			return Field(EFieldUse::Required) && Elements(EX_EndSetConst, 1);
		case EX_ArrayConst:
			return Field(EFieldUse::Required) && Elements(EX_EndArrayConst, 1);
		case EX_MapConst:
			return Field(EFieldUse::Required) && Field(EFieldUse::Required) && Elements(EX_EndMapConst, 2);
		case EX_StructConst:
			return StructInitializer();
		default:
			return false;
		}
	}

	bool Context(EUse Use)
	{
		if (Reader.Peek() == EX_InterfaceContext && !Byte(EX_InterfaceContext))
		{
			return false;
		}
		int32 Skip;
		if (!Expression() || !Immediate(Skip) || !Field(EFieldUse::Optional))
		{
			return false;
		}
		const int32 Start = Address;
		return Expression(Use == EUse::Statement ? EUse::Effect : Use) && Address - Start == Skip;
	}

	bool SwitchValue()
	{
		uint16 Cases;
		int32 End;
		if (!Immediate(Cases) || !Immediate(End) || !Expression(EUse::Location))
		{
			return false;
		}
		for (int32 I = 0; I < Cases; ++I)
		{
			int32 Next;
			if (!Expression() || !Immediate(Next) || !Expression() || Address != Next)
			{
				return false;
			}
		}
		return Expression() && Address == End;
	}

	bool Call(EExprToken Op)
	{
		int32 Target;
		if (!Object(Target) || !IsFunction(ClassOf(Package, Target)) || (Op == EX_CallMath && Target >= 0))
		{
			return false;
		}
		if (Op == EX_CallMulticastDelegate && !Expression(EUse::Location))
		{
			return false;
		}
		if (Target < 0)
		{
			int32 Expected = INDEX_NONE;
			return (!Code.Bindings || Code.Bindings->Parameters(Target, Op, Expected)) &&
			       Sequence(EX_EndFunctionParms, Expected);
		}
		const FDeclaration* Callee = Code.Declarations.Find(Target);
		if (!Callee || ((Op == EX_CallMulticastDelegate) != ((Callee->FunctionFlags & FUNC_MulticastDelegate) != 0)) ||
		    (Op == EX_LocalFinalFunction && (Callee->FunctionFlags & (FUNC_Native | FUNC_NetFuncFlags))))
		{
			return false;
		}
		if (IsGraph(Package, Target))
		{
			// The compiler emits the graph entry as a patched int literal.
			// A general integer expression would let script choose any byte.
			int32 Entry;
			return Callee->Parameters == 1 && Byte(EX_IntConst) && Immediate(Entry) && Byte(EX_EndFunctionParms) &&
			       Code.Transfer(Target, Entry);
		}
		return Sequence(EX_EndFunctionParms, Callee->Parameters);
	}

	bool Jump()
	{
		int32 Target;
		return Immediate(Target) && Code.Transfer(Index, Target);
	}

	bool Literal(EExprToken Op)
	{
		switch (Op)
		{
		case EX_Self:
		case EX_True:
		case EX_False:
		case EX_IntZero:
		case EX_IntOne:
		case EX_NoObject:
		case EX_NoInterface:
			return true;
		case EX_ByteConst:
		case EX_IntConstByte:
			return Raw(1);
		case EX_IntConst:
		case EX_FloatConst:
			return Raw(4);
		case EX_Int64Const:
		case EX_UInt64Const:
		case EX_DoubleConst:
			return Raw(8);
		case EX_Vector3fConst:
			return Raw(12);
		case EX_RotationConst:
		case EX_VectorConst:
			return Raw(24);
		case EX_TransformConst:
			return Raw(80);
		case EX_NameConst:
		case EX_InstanceDelegate:
		{
			FSymbol Name;
			return Symbol(Name);
		}
		case EX_ObjectConst:
		{
			int32 Ref;
			return Object(Ref);
		}
		case EX_PropertyConst:
			return Field(EFieldUse::Required);
		case EX_BitFieldConst:
			return Field(EFieldUse::Bit) && (Reader.Peek() == 0 || Reader.Peek() == 1) && Raw(1);
		case EX_TextConst:
			return TextLiteral();
		case EX_StringConst:
			return StringData<uint8>();
		case EX_UnicodeStringConst:
			return StringData<uint16>();
		case EX_FieldPathConst:
		case EX_SoftObjectConst:
			return StringLiteral();
		case EX_SkipOffsetConst:
			return Jump();
		case EX_ArrayConst:
		case EX_SetConst:
		case EX_MapConst:
		case EX_StructConst:
			return Container(Op);
		default:
			return false;
		}
	}

	bool Control(EExprToken Op)
	{
		switch (Op)
		{
		case EX_Return:
			return Function.ReturnParameter.IsSet() ? Byte(EX_LocalOutVariable) && Field(EFieldUse::Return)
			                                        : Byte(EX_Nothing);
		case EX_PushExecutionFlow:
			if (Address == 1)
			{
				bReturnPushed = true;
			}
			return Jump();
		case EX_Jump:
			return Jump();
		case EX_JumpIfNot:
			return Jump() && Expression();
		case EX_ComputedJump:
			// The generated ubergraph dispatcher is the only dynamic jump.
			// All in-package callers and fast stubs must use checked entries.
			if (!IsGraph(Package, Index) || bDispatched || Function.Parameters != 1 || !Byte(EX_LocalVariable) ||
			    !Field(EFieldUse::EventEntry))
			{
				return false;
			}
			bDispatched = true;
			return true;
		case EX_PopExecutionFlow:
			return bReturnPushed;
		case EX_PopExecutionFlowIfNot:
			return bReturnPushed && Expression();
		case EX_Assert:
			return Raw(3) && Expression();
		case EX_WireTracepoint:
		case EX_Tracepoint:
		case EX_Breakpoint:
			return true;
		case EX_NothingInt32:
			return Raw(4);
		default:
			// Instrumentation events are stripped incompletely in a raw
			// editor dump and cannot be reconstructed as runtime operands.
			return false;
		}
	}

	bool Operation(EExprToken Op, EUse Use)
	{
		FSymbol Name;
		switch (Op)
		{
		case EX_LocalVariable:
			return Field(EFieldUse::Local);
		case EX_LocalOutVariable:
			return Field(EFieldUse::Output);
		case EX_InstanceVariable:
		case EX_DefaultVariable:
			return Field(EFieldUse::Instance);
		case EX_ClassSparseDataVariable:
			return Field(EFieldUse::Member);
		case EX_StructMemberContext:
			return Field(EFieldUse::Member) && Expression(EUse::Location);
		case EX_ArrayGetByRef:
			return Expression(EUse::Location) && Expression();
		case EX_Context:
		case EX_ClassContext:
		case EX_Context_FailSilent:
			return Context(Use);
		case EX_LocalFinalFunction:
		case EX_FinalFunction:
		case EX_CallMath:
		case EX_CallMulticastDelegate:
			return Use != EUse::Location && Call(Op);
		case EX_LocalVirtualFunction:
		case EX_VirtualFunction:
			return Use != EUse::Location && Symbol(Name) && ValidName(Name) &&
			       !Package.Names[Name.Index].StartsWith(TEXT("ExecuteUbergraph_")) && Sequence(EX_EndFunctionParms);
		case EX_Let:
			return Field(EFieldUse::Optional) && Expression(EUse::Location) && Expression();
		case EX_LetBool:
		case EX_LetObj:
		case EX_LetWeakObjPtr:
		case EX_LetDelegate:
		case EX_LetMulticastDelegate:
		case EX_AddMulticastDelegate:
		case EX_RemoveMulticastDelegate:
			return Expression(EUse::Location) && Expression();
		case EX_LetValueOnPersistentFrame:
			return Field(EFieldUse::Persistent) && Expression();
		case EX_BindDelegate:
			return Symbol(Name) && ValidName(Name) && Expression(EUse::Location) && Expression();
		case EX_ClearMulticastDelegate:
			return Expression(EUse::Location);
		case EX_SetArray:
		case EX_SetSet:
		case EX_SetMap:
			return Use != EUse::Location && Container(Op);
		case EX_SwitchValue:
			return Use == EUse::Value && SwitchValue();
		case EX_Cast:
		{
			uint8 Cast;
			return Use == EUse::Value && Immediate(Cast) && Cast >= CST_ObjectToBool && Cast <= CST_FloatToDouble &&
			       Expression();
		}
		case EX_DynamicCast:
		case EX_MetaCast:
		case EX_ObjToInterfaceCast:
		case EX_CrossInterfaceCast:
		case EX_InterfaceToObjCast:
		{
			int32 Class;
			return Use == EUse::Value && Object(Class) && IsClass(ClassOf(Package, Class)) && Expression();
		}
		case EX_Nothing:
			return Use != EUse::Location;
		default:
			if (Use == EUse::Statement)
			{
				return Control(Op);
			}
			return Use == EUse::Value && Literal(Op);
		}
	}

	bool Expression(EUse Use = EUse::Value)
	{
		uint8 Token;
		if (Depth >= 48 || Code.ExpressionsLeft-- <= 0 || !Immediate(Token))
		{
			return false;
		}
		++Depth;
		const bool bOk = Operation(static_cast<EExprToken>(Token), Use);
		--Depth;
		return bOk;
	}

	FPackageCode& Code;
	const FPortablePackage& Package;
	const int32 Index;
	FDeclaration& Function;
	FReader Reader;
	int32 Address = 0;
	int32 Depth = 0;
	bool bDispatched = false;
	bool bReturnPushed = false;
};
} // namespace

bool CheckInstructions(const FPortablePackage& Package, FDeclarations& Declarations, FString& Error,
                       FBindings* Bindings)
{
	FPackageCode Code{Package, Declarations, HasFieldPathSchema(Package), Bindings, {}};
	for (auto& Pair : Declarations)
	{
		FScriptReader Script(Code, Pair.Key, Pair.Value);
		if (!Script.Validate())
		{
			Error = FString::Printf(TEXT("Invalid Kismet instruction or reference in %s.%s near export byte %d."),
			                        *Package.PackageName, *Package.Exports[Pair.Key - 1].ObjectName, Script.Offset());
			return false;
		}
	}
	for (const FTransfer& Target : Code.Targets)
	{
		const FDeclaration* Function = Declarations.Find(Target.Function);
		if (!Function || Target.Address >= Function->VMSize || !Function->Statements[Target.Address])
		{
			Error =
			    FString::Printf(TEXT("Invalid Kismet control transfer to %s.%s at VM byte %d."), *Package.PackageName,
			                    *Package.Exports[Target.Function - 1].ObjectName, Target.Address);
			return false;
		}
	}
	return true;
}
} // namespace ModContent::Program

namespace ModContent
{
bool ValidatePrograms(const FPortableContent& Content, FString& Error)
{
	for (const FPortablePackage& Package : Content.Packages)
	{
		Program::FDeclarations Declarations;
		if (!Program::ReadDeclarations(Package, Declarations, Error) ||
		    !Program::CheckInstructions(Package, Declarations, Error, nullptr))
		{
			return false;
		}
	}
	return true;
}
} // namespace ModContent
