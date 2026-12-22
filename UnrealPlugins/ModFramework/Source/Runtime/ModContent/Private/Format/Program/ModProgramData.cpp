// Copyright (c) 2026 Nelaric Contributors
/** @file ModProgramData.cpp
 * @brief Finds Kismet code by parsing the owning type's serialized fields.
 */
#include "ModProgramData.h"

#include "Algo/BinarySearch.h"
#include "Properties/ModRigValidation.h"
#include "UObject/CoreObjectVersion.h"
#include "UObject/FrameworkObjectVersion.h"
#include "UObject/ObjectMacros.h"
#include "UObject/Script.h"

namespace ModContent::Program
{
FStringView ClassOf(const FPortablePackage& Package, int32 Reference)
{
	if (Reference < 0)
	{
		return Package.Imports[-Reference - 1].ClassName;
	}
	if (!Reference)
	{
		return {};
	}
	const int32 Class = Package.Exports[Reference - 1].Class;
	return Class < 0 ? FStringView(Package.Imports[-Class - 1].ObjectName)
	                 : FStringView(Package.Exports[Class - 1].ObjectName);
}

bool IsFunction(FStringView ClassName)
{
	return ClassName == TEXT("Function") || ClassName == TEXT("DelegateFunction") ||
	       ClassName == TEXT("SparseDelegateFunction");
}

bool IsClass(FStringView ClassName)
{
	return ClassName == TEXT("Class") || ClassName.EndsWith(TEXT("GeneratedClass"));
}

bool IsStruct(FStringView ClassName)
{
	return ClassName == TEXT("ScriptStruct") || ClassName == TEXT("UserDefinedStruct") ||
	       ClassName.EndsWith(TEXT("GeneratedStruct")) || ClassName == TEXT("PropertyBag");
}

namespace
{
constexpr int32 MaxFields = 65535;
constexpr int32 MaxCodeSize = 16 * 1024 * 1024;

// These custom versions determine the framing of the child and property lists.
bool CurrentFieldSchema(const FPortablePackage& Package)
{
	bool bFields = false;
	bool bChildren = false;
	for (const FPortableVersion& Entry : Package.CustomVersions)
	{
		if (Entry.Key == FCoreObjectVersion::GUID)
		{
			bFields = Entry.Version >= FCoreObjectVersion::FProperties;
		}
		else if (Entry.Key == FFrameworkObjectVersion::GUID)
		{
			bChildren = Entry.Version >= FFrameworkObjectVersion::RemoveUField_Next;
		}
	}
	return bFields && bChildren;
}

bool IsNone(const FPortablePackage& Package, FSymbol Name)
{
	return Name.Number == 0 && Package.Names[Name.Index] == TEXT("None");
}

// ValidateProperties checks all tagged streams before this pass. Seek
// to the end of that verified region to consume the optional object GUID.
bool ReadGuid(FReader& Reader)
{
	uint32 HasGuid;
	return Reader.Read(HasGuid) && (!HasGuid || (HasGuid == 1 && Reader.Skip(16)));
}

/// Reads the property declarations that precede the serialized script.
class FFields
{
public:
	FFields(const FPortablePackage& InPackage, FReader& InReader, FDeclaration& InDeclaration)
	    : Package(InPackage), Reader(InReader), Declaration(InDeclaration)
	{
	}

	bool ReadList()
	{
		int32 Count;
		if (!Reader.Read(Count) || Count < 0 || Count > MaxFields)
		{
			return false;
		}
		for (int32 I = 0; I < Count; ++I)
		{
			int32 Index;
			if (!ReadField(0, Index))
			{
				return false;
			}
			const FFieldInfo& Field = Declaration.Fields[Index];
			if (Declaration.Roots.Contains(Field.Name.Key()))
			{
				return false;
			}
			Declaration.Roots.Add(Field.Name.Key(), Index);
			if (Field.Flags & CPF_ReturnParm)
			{
				if (Declaration.ReturnParameter.IsSet() || !(Field.Flags & CPF_Parm) || !(Field.Flags & CPF_OutParm))
				{
					return false;
				}
				Declaration.ReturnParameter = Field.Name.Key();
			}
			else if (Field.Flags & CPF_Parm)
			{
				++Declaration.Parameters;
			}
		}
		return Declaration.Parameters + (Declaration.ReturnParameter.IsSet() ? 1 : 0) <= MAX_uint8;
	}

private:
	bool ReadField(int32 Depth, int32& Index)
	{
		FFieldInfo Field;
		FSymbol Type, Notify;
		int32 Dimension, Size;
		if (Depth >= 32 || Declaration.Fields.Num() >= MaxFields || !Reader.Name(Type) || Type.Number ||
		    !Reader.Name(Field.Name) || IsNone(Package, Field.Name) || !Reader.Skip(4) || !Reader.Read(Dimension) ||
		    Dimension <= 0 || Dimension > MaxFields || !Reader.Read(Size) || Size <= 0 ||
		    Size > (1 << 24) / Dimension || !Reader.Read(Field.Flags) ||
		    (Field.Flags & (CPF_EditorOnly | CPF_ComputedFlags)) || !Reader.Skip(2) || !Reader.Name(Notify) ||
		    !Reader.Skip(1))
		{
			return false;
		}
		if (!Depth)
		{
			// The package count alone does not bound the native allocation.
			// Fields have independently declared array extents and strides.
			const int32 Capacity = Size * Dimension;
			if (Capacity > RemainingStorage || ((Field.Flags & CPF_Parm) && Capacity > RemainingParameters))
			{
				return false;
			}
			RemainingStorage -= Capacity;
			if (Field.Flags & CPF_Parm)
			{
				RemainingParameters -= Capacity;
			}
		}
		if (!Depth && !(Field.Flags & CPF_Transient))
		{
			if (Dimension > MaxFields - Declaration.Members)
			{
				return false;
			}
			Declaration.Members += Dimension;
		}
		Field.Type = Type.Index;
		if (!ReadType(Field, Depth) || Declaration.Fields.Num() >= MaxFields)
		{
			return false;
		}
		Index = Declaration.Fields.Add(Field);
		return true;
	}

	bool ReadType(FFieldInfo& Field, int32 Depth)
	{
		const FString& Type = Package.Names[Field.Type];
		if (Type == TEXT("ArrayProperty") || Type == TEXT("SetProperty") || Type == TEXT("OptionalProperty") ||
		    Type == TEXT("MapProperty"))
		{
			return ReadField(Depth + 1, Field.Inner) &&
			       (Type != TEXT("MapProperty") || ReadField(Depth + 1, Field.MapValue));
		}
		if (Type == TEXT("BoolProperty"))
		{
			uint8 Width, Offset, Size, Native;
			return Reader.Read(Width) && (Width == 1 || Width == 2 || Width == 4 || Width == 8) &&
			       Reader.Read(Offset) && Offset < Width && Reader.Skip(2) && Reader.Read(Size) && Size == Width &&
			       Reader.Read(Native) && Native <= 1;
		}
		if (Type == TEXT("FieldPathProperty"))
		{
			FSymbol Target;
			return Reader.Name(Target) && !IsNone(Package, Target);
		}

		int32 Ref;
		if (Type == TEXT("ByteProperty") || Type == TEXT("EnumProperty"))
		{
			if (!Reader.Object(Ref) || (Ref && !ClassOf(Package, Ref).EndsWith(TEXT("Enum"))))
			{
				return false;
			}
			return Type == TEXT("ByteProperty") || (Ref && ReadField(Depth + 1, Field.Inner));
		}
		if (Type == TEXT("StructProperty"))
		{
			return Reader.Object(Ref) && IsStruct(ClassOf(Package, Ref));
		}
		if (Type == TEXT("DelegateProperty") || Type == TEXT("MulticastDelegateProperty") ||
		    Type == TEXT("MulticastInlineDelegateProperty") || Type == TEXT("MulticastSparseDelegateProperty"))
		{
			return Reader.Object(Ref) && IsFunction(ClassOf(Package, Ref));
		}
		if (Type == TEXT("ClassProperty") || Type == TEXT("SoftClassProperty"))
		{
			return Reader.Object(Ref) && IsClass(ClassOf(Package, Ref)) && Reader.Object(Ref) &&
			       IsClass(ClassOf(Package, Ref));
		}
		if (Type == TEXT("ObjectProperty") || Type == TEXT("InterfaceProperty") || Type == TEXT("WeakObjectProperty") ||
		    Type == TEXT("LazyObjectProperty") || Type == TEXT("SoftObjectProperty"))
		{
			return Reader.Object(Ref) && IsClass(ClassOf(Package, Ref));
		}
		return Type == TEXT("DoubleProperty") || Type == TEXT("FloatProperty") || Type == TEXT("IntProperty") ||
		       Type == TEXT("Int8Property") || Type == TEXT("Int16Property") || Type == TEXT("Int64Property") ||
		       Type == TEXT("UInt16Property") || Type == TEXT("UInt32Property") || Type == TEXT("UInt64Property") ||
		       Type == TEXT("NameProperty") || Type == TEXT("StrProperty") || Type == TEXT("TextProperty") ||
		       Type == TEXT("Utf8StrProperty") || Type == TEXT("AnsiStrProperty");
	}

	const FPortablePackage& Package;
	FReader& Reader;
	FDeclaration& Declaration;
	int32 RemainingStorage = 16 * 1024 * 1024;
	int32 RemainingParameters = MAX_uint16;
};

bool ReadChildren(FReader& Reader, const FPortablePackage& Package, int32 Owner)
{
	int32 Count;
	if (!Reader.Read(Count) || Count < 0 || Count > MaxFields)
	{
		return false;
	}
	TSet<int32> Seen;
	for (int32 I = 0; I < Count; ++I)
	{
		int32 Ref;
		if (!Reader.Object(Ref))
		{
			return false;
		}
		// Filtering an editor-only child can leave a null in the saved
		// chain. Native UStruct explicitly discards those entries.
		if (!Ref)
		{
			continue;
		}
		if (Ref < 0 || Package.Exports[Ref - 1].Outer != Owner || Seen.Contains(Ref) ||
		    !IsFunction(ClassOf(Package, Ref)))
		{
			return false;
		}
		Seen.Add(Ref);
	}
	return true;
}

bool FunctionSuffix(FReader& Reader, FDeclaration& Out, FStringView Type)
{
	if (!Reader.Read(Out.FunctionFlags) || (Out.FunctionFlags & (FUNC_Native | FUNC_DLLImport | FUNC_EditorOnly)) ||
	    ((Out.FunctionFlags & FUNC_Net) && !Reader.Skip(2)) || !Reader.Object(Out.EventGraph) || Out.EventGraph < 0 ||
	    !Reader.Read(Out.Entry) || Out.Entry < 0 || (!Out.EventGraph && Out.Entry != 0))
	{
		return false;
	}
	if (Type == TEXT("SparseDelegateFunction"))
	{
		FSymbol Name;
		if (!Reader.Name(Name) || !Reader.Name(Name))
		{
			return false;
		}
	}
	return Reader.Peek() == INDEX_NONE;
}

// The generated rig class serializes a copy of its CDO's VM. The
// loader executes that copy. Require both the bytes and their symbols
// to agree with the independently validated native VM export.
using FRigMachines = TMap<int32, const FPortableExport*>;

bool MatchRigProgram(FReader& Reader, const FPortableExport& Class, const FRigMachines& Machines)
{
	if (Reader.NextFixup() < 1)
	{
		return false;
	}
	const FRelocation& Default = Class.Relocations[Reader.NextFixup() - 1];
	const FPortableExport* Machine = Machines.FindRef(Default.Index);
	int32 Tags;
	if (Default.Kind != ERelocation::Object || Default.Index <= 0 || !Machine || !Reader.Read(Tags) || Tags < 0 ||
	    Tags > MaxFields)
	{
		return false;
	}
	// UBlueprintGeneratedClass writes its cooked editor tags before
	// either Control Rig or RigVM appends the native program.
	for (int32 I = 0; I < Tags; ++I)
	{
		FSymbol Key;
		int32 Length;
		if (!Reader.Name(Key) || !Reader.Read(Length) || Length < -65535 || Length > 65535)
		{
			return false;
		}
		const int32 Width = Length < 0 ? 2 : 1;
		if (!Reader.Skip(Width * FMath::Abs(Length)) ||
		    (Length && (Class.Data[Reader.Tell() - 1] || (Width == 2 && Class.Data[Reader.Tell() - 2]))))
		{
			return false;
		}
	}
	const int32 Start = Reader.Tell();
	const int32 First = Reader.NextFixup();
	if (!Reader.Span(Machine->Data.Num()) || Reader.NextFixup() - First != Machine->Relocations.Num() ||
	    FMemory::Memcmp(Class.Data.GetData() + Start, Machine->Data.GetData(), Machine->Data.Num()))
	{
		return false;
	}
	for (int32 I = 0; I < Machine->Relocations.Num(); ++I)
	{
		const auto& A = Class.Relocations[First + I];
		const auto& B = Machine->Relocations[I];
		if (A.Offset - Start != B.Offset || A.Kind != B.Kind || A.Index != B.Index || A.Number != B.Number)
		{
			return false;
		}
	}
	int32 PublicFunctions;
	return Reader.Read(PublicFunctions) && PublicFunctions >= 0 && PublicFunctions <= MaxFields &&
	       (PublicFunctions ? PublicFunctions <= (Class.Data.Num() - Reader.Tell()) / 4 : Reader.Peek() == INDEX_NONE);
}

bool ClassSuffix(FReader& Reader, const FPortablePackage& Package, int32 Owner)
{
	int32 Count, Ref;
	if (!Reader.Read(Count) || Count < 0 || Count > Package.Exports.Num())
	{
		return false;
	}
	FSymbol Name;
	TSet<int32> Functions;
	for (int32 I = 0; I < Count; ++I)
	{
		if (!Reader.Name(Name) || IsNone(Package, Name) || !Reader.Object(Ref) || Ref <= 0 ||
		    !IsFunction(ClassOf(Package, Ref)) || Package.Exports[Ref - 1].Outer != Owner || Functions.Contains(Ref))
		{
			return false;
		}
		FString Key = Package.Names[Name.Index];
		if (Name.Number)
		{
			Key += TEXT("_") + FString::FromInt(Name.Number - 1);
		}
		if (!Key.Equals(Package.Exports[Ref - 1].ObjectName, ESearchCase::IgnoreCase))
		{
			return false;
		}
		Functions.Add(Ref);
	}
	uint32 Flags;
	if (!Reader.Read(Flags) || (Flags & (CLASS_Native | CLASS_Intrinsic)) || !Reader.Object(Ref) ||
	    !IsClass(ClassOf(Package, Ref)) || !Reader.Name(Name) || !Reader.Object(Ref) || !Reader.Read(Count) ||
	    Count < 0 || Count > MaxFields)
	{
		return false;
	}
	for (int32 I = 0; I < Count; ++I)
	{
		int32 Offset;
		uint32 ByBlueprint;
		if (!Reader.Object(Ref) || !IsClass(ClassOf(Package, Ref)) || !Reader.Read(Offset) || Offset ||
		    !Reader.Read(ByBlueprint) || ByBlueprint != 1)
		{
			return false;
		}
	}
	uint32 Deprecated, Cooked;
	return Reader.Read(Deprecated) && !Deprecated && Reader.Name(Name) && IsNone(Package, Name) &&
	       Reader.Read(Cooked) && Cooked == 1 && Reader.Object(Ref) && Ref > 0 &&
	       Package.Exports[Ref - 1].Class == Owner && (Package.Exports[Ref - 1].ObjectFlags & RF_ClassDefaultObject);
}

bool ReadDeclaration(FReader& Reader, const FPortablePackage& Package, int32 Owner, FStringView Type, FDeclaration& Out)
{
	const FPortableExport& Export = Package.Exports[Owner - 1];
	int32 Super, Size;
	if ((Export.ObjectFlags & RF_ClassDefaultObject) || Export.ScriptStart != 0 || Export.ScriptEnd < 9 ||
	    !ReadGuid(Reader) || !Reader.Object(Super) || Super != Export.Super ||
	    (Super &&
	     (IsFunction(Type) != IsFunction(ClassOf(Package, Super)) ||
	      IsClass(Type) != IsClass(ClassOf(Package, Super)) || IsStruct(Type) != IsStruct(ClassOf(Package, Super)))) ||
	    !ReadChildren(Reader, Package, Owner) || !FFields(Package, Reader, Out).ReadList() ||
	    !Reader.Read(Out.VMSize) || Out.VMSize < 0 || Out.VMSize > MaxCodeSize || !Reader.Read(Size) || Size < 0 ||
	    Size > MaxCodeSize || (Size == 0) != (Out.VMSize == 0))
	{
		return false;
	}
	Out.Begin = Reader.Tell();
	Out.FirstFixup = Reader.NextFixup();
	if (!Reader.Span(Size))
	{
		return false;
	}
	Out.End = Reader.Tell();
	if (IsFunction(Type))
	{
		return FunctionSuffix(Reader, Out, Type);
	}
	// Only UFunction owns executable Kismet in a cooked Blueprint package.
	return !Size && (IsClass(Type) ? ClassSuffix(Reader, Package, Owner) : Reader.Skip(4));
}
} // namespace

bool ReadDeclarations(const FPortablePackage& Package, FDeclarations& Out, FString& Error)
{
	TOptional<bool> HasFieldSchema;
	TOptional<FRigMachines> Machines;
	int32 RemainingCode = 128 * 1024 * 1024;
	int32 RemainingFields = 262144;
	for (int32 Index = 1; Index <= Package.Exports.Num(); ++Index)
	{
		const FStringView Type = ClassOf(Package, Index);
		if (Type == TEXT("VerseFunction") || Type == TEXT("VerseClass") || Type == TEXT("VerseStruct") ||
		    Type == TEXT("Struct") || Type == TEXT("LinkerPlaceholderFunction") ||
		    Type == TEXT("LinkerPlaceholderClass"))
		{
			Error = TEXT("Unsupported executable type in portable content: ") + Package.Exports[Index - 1].ObjectName;
			return false;
		}
		if (!IsFunction(Type) && !IsClass(Type) && !IsStruct(Type))
		{
			if (Package.Exports[Index - 1].Super != 0)
			{
				Error = TEXT("Unexpected superclass on ordinary export ") + Package.Exports[Index - 1].ObjectName;
				return false;
			}
			continue;
		}
		if (!HasFieldSchema.IsSet())
		{
			HasFieldSchema = CurrentFieldSchema(Package);
		}
		const FPortableExport& Export = Package.Exports[Index - 1];
		const int32 First = Algo::LowerBoundBy(Export.Relocations, Export.ScriptEnd, &FRelocation::Offset);
		FReader Reader(Export, Export.ScriptEnd, Export.Data.Num(), First);
		FDeclaration& Declaration = Out.Add(Index);
		if (!HasFieldSchema.GetValue() || !ReadDeclaration(Reader, Package, Index, Type, Declaration) ||
		    Declaration.VMSize > RemainingCode || Declaration.Fields.Num() > RemainingFields)
		{
			Error = FString::Printf(TEXT("Invalid portable type declaration in %s.%s at byte %d."),
			                        *Package.PackageName, *Export.ObjectName, Reader.Tell());
			return false;
		}
		if (Type == TEXT("ControlRigBlueprintGeneratedClass") || Type == TEXT("RigVMBlueprintGeneratedClass"))
		{
			if (!Machines.IsSet())
			{
				Machines.Emplace();
				for (const auto& Item : Package.Exports)
				{
					if (RigValidation::Identify(Package, Item) == RigValidation::ERecord::VirtualMachine &&
					    Item.Outer > 0 && (Package.Exports[Item.Outer - 1].ObjectFlags & RF_ClassDefaultObject))
					{
						if (Machines->Contains(Item.Outer))
						{
							Error = TEXT("Ambiguous RigVM programs under the same class default object.");
							return false;
						}
						Machines->Add(Item.Outer, &Item);
					}
				}
			}
			if (!MatchRigProgram(Reader, Export, Machines.GetValue()))
			{
				Error = TEXT("Rig class and default object have different programs in ") + Export.ObjectName;
				return false;
			}
		}
		RemainingCode -= Declaration.VMSize;
		RemainingFields -= Declaration.Fields.Num();
	}
	return true;
}
} // namespace ModContent::Program
