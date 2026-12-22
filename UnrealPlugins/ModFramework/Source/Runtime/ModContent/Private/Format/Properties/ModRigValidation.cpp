// Copyright (c) 2026 Nelaric Contributors
/** @file ModRigValidation.cpp
 * @brief Checks the native Control Rig and RigVM serialization formats.
 */
#include "ModRigValidation.h"

#include "Misc/Compression.h"
#include "UObject/ObjectMacros.h"

namespace ModContent::RigValidation
{
ERecord Identify(const FPortablePackage& Package, const FPortableExport& Object)
{
	if (Object.Class >= 0 || (Object.ObjectFlags & RF_ClassDefaultObject))
	{
		return ERecord::None;
	}
	const auto& Type = Package.Imports[-Object.Class - 1];
	if (Type.Outer >= 0 || Type.ClassPackage != TEXT("/Script/CoreUObject") || Type.ClassName != TEXT("Class"))
	{
		return ERecord::None;
	}
	const FString& Module = Package.Imports[-Type.Outer - 1].ObjectName;
	if (Module.Equals(TEXT("/Script/ControlRig"), ESearchCase::CaseSensitive) &&
	    Type.ObjectName.Equals(TEXT("RigHierarchy"), ESearchCase::CaseSensitive))
	{
		return ERecord::Hierarchy;
	}
	if (Module.Equals(TEXT("/Script/RigVM"), ESearchCase::CaseSensitive) &&
	    Type.ObjectName.Equals(TEXT("RigVM"), ESearchCase::CaseSensitive))
	{
		return ERecord::VirtualMachine;
	}
	return ERecord::None;
}

namespace
{
constexpr int32 MaxProgramBytes = 64 * 1024 * 1024;
constexpr int32 MaxElements = 65535;
constexpr int32 MaxInstructions = 1024 * 1024;

// UE 5.6 writes a byte opcode followed by the serialized operator.
// Most operators repeat their opcode, whereas Exit and EndBlock do not.
enum class EOp : uint8
{
	Zero = 65,
	BoolFalse,
	BoolTrue,
	Copy,
	Increment,
	Decrement,
	Equals,
	NotEquals,
	Jump,
	Forward,
	Backward,
	JumpIf,
	ForwardIf,
	BackwardIf,
	ChangeType,
	Exit,
	BeginBlock,
	EndBlock,
	ArrayReset,
	ArrayNum,
	ArraySetNum,
	ArrayGet,
	ArraySet,
	ArrayAdd,
	ArrayInsert,
	ArrayRemove,
	ArrayFind,
	ArrayAppend,
	ArrayClone,
	ArrayIterator,
	ArrayUnion,
	ArrayDifference,
	ArrayIntersection,
	ArrayReverse,
	Invoke,
	Branch,
	Execute,
	Run,
	Traits
};

/// Bounds all native reads and consumes fixups only at typed positions.
struct FReader
{
	const FPortableExport& Source;
	int32 Pos = 0;
	int32 Next = 0;
	int32 HighestBranch = INDEX_NONE;

	bool End() const
	{
		return Pos == Source.Data.Num() && Next == Source.Relocations.Num();
	}

	bool Skip(int32 Length)
	{
		if (Length < 0 || Length > Source.Data.Num() - Pos ||
		    (Source.Relocations.IsValidIndex(Next) && Source.Relocations[Next].Offset < Pos + Length))
		{
			return false;
		}
		Pos += Length;
		return true;
	}

	template <typename T> bool Read(T& Value)
	{
		if (!Skip(sizeof(T)))
		{
			return false;
		}
		FMemory::Memcpy(&Value, Source.Data.GetData() + Pos - sizeof(T), sizeof(T));
		return true;
	}

	bool Word(int32 Expected)
	{
		int32 Value;
		return Read(Value) && Value == Expected;
	}

	bool Count(int32& Value, int32 Limit = MaxElements)
	{
		return Read(Value) && Value >= 0 && Value <= Limit;
	}

	bool Symbol(ERelocation Kind, int32 Width)
	{
		if (!Source.Relocations.IsValidIndex(Next) || Source.Relocations[Next].Kind != Kind ||
		    Source.Relocations[Next].Offset != Pos)
		{
			return false;
		}
		++Next;
		Pos += Width;
		return true;
	}

	bool Name()
	{
		return Symbol(ERelocation::Name, 8);
	}

	bool String()
	{
		int32 Length;
		if (!Read(Length) || Length < -MaxElements || Length > MaxElements)
		{
			return false;
		}
		if (!Length)
		{
			return true;
		}
		const int32 Width = Length < 0 ? 2 : 1;
		return Skip(FMath::Abs(Length) * Width) && !Source.Data[Pos - 1] && (Width == 1 || !Source.Data[Pos - 2]);
	}

	bool Hierarchy(int32 RigVersion)
	{
		// FRigHierarchySerializationSettings, followed by the unique
		// names and a bounded raw or Oodle-compressed element archive.
		int32 Names, Raw, Compressed, Size;
		if (!Word(RigVersion) || !Word(1) || !Word(1) || !Word(1) || !Word(1) || !Word(0) || !Word(1) || !Word(0) ||
		    !Word(0) || !Count(Names, MaxInstructions))
		{
			return false;
		}
		for (int32 I = 0; I < Names; ++I)
		{
			if (!Name())
			{
				return false;
			}
		}
		if (!Count(Raw, MaxProgramBytes) || Raw < 20 || !Count(Compressed, 1) || !Count(Size, Raw) || !Size ||
		    (Compressed ? Size >= Raw : Size != Raw) || !Skip(Size) || !End())
		{
			return false;
		}
		const uint8* Payload = Source.Data.GetData() + Pos - Size;
		TArray<uint8> Storage;
		if (Compressed)
		{
			Storage.SetNumUninitialized(Raw);
			if (!FCompression::IsFormatValid(NAME_Oodle) ||
			    !FCompression::UncompressMemory(NAME_Oodle, Storage.GetData(), Raw, Payload, Size))
			{
				return false;
			}
			Payload = Storage.GetData();
		}
		// Each element key holds two indices into the private name
		// table. Keep room for the three maps and the component count.
		const int32 Elements = FPlatformMemory::ReadUnaligned<int32>(Payload);
		if (Elements < 0 || Elements > MaxElements || Elements > (Raw - 20) / 8)
		{
			return false;
		}
		for (int32 Index = 0; Index < Elements * 2; ++Index)
		{
			if (FPlatformMemory::ReadUnaligned<uint32>(Payload + 4 + Index * 4) >= uint32(Names))
			{
				return false;
			}
		}
		return true;
	}

	bool Paths()
	{
		int32 Num;
		if (!Count(Num))
		{
			return false;
		}
		for (int32 I = 0; I < Num; ++I)
		{
			int32 Property;
			if (!Count(Property) || !String() || !String())
			{
				return false;
			}
		}
		return true;
	}

	bool Operands(int32 Num)
	{
		for (int32 I = 0; I < Num; ++I)
		{
			uint8 Memory;
			uint16 Index;
			if (!Read(Memory) || Memory > 3 || !Read(Index) || Index == MAX_uint16 || !Skip(2))
			{
				return false;
			}
		}
		return true;
	}

	bool Instruction(int32 Index, int32 Total, int32 Functions)
	{
		EOp Op, Repeated;
		if (!Read(Op))
		{
			return false;
		}
		if (Op == EOp::Exit || Op == EOp::EndBlock)
		{
			return true;
		}
		if (Op == EOp::Invoke)
		{
			return String();
		}
		if (!Read(Repeated) || Repeated != Op)
		{
			return false;
		}
		if (Op == EOp::Execute)
		{
			uint16 Function, Arguments, Start, Predicates;
			if (!Read(Function) || Function >= Functions || !Read(Arguments) || !Read(Start) || !Read(Predicates) ||
			    int32(Start) + Predicates > MAX_uint16)
			{
				return false;
			}
			if (Predicates)
			{
				HighestBranch = FMath::Max(HighestBranch, int32(Start) + Predicates - 1);
			}
			return Operands(Arguments);
		}
		if (Op >= EOp::Jump && Op <= EOp::BackwardIf)
		{
			const bool Conditional = Op >= EOp::JumpIf;
			int32 Offset, Condition;
			if ((Conditional && !Operands(1)) || !Count(Offset, Total) || (Conditional && !Count(Condition, 1)))
			{
				return false;
			}
			if (Op == EOp::Forward || Op == EOp::ForwardIf)
			{
				return Index + Offset < Total;
			}
			return Op == EOp::Backward || Op == EOp::BackwardIf ? Offset <= Index : Offset < Total;
		}
		switch (Op)
		{
		case EOp::Branch:
		{
			int32 Branch;
			if (!Operands(1) || !Count(Branch, MaxInstructions))
			{
				return false;
			}
			HighestBranch = FMath::Max(HighestBranch, Branch);
			return true;
		}
		case EOp::Run:
		{
			int32 First, Last;
			return Operands(1) && Count(First, Total - 1) && Count(Last, Total - 1) && First <= Last;
		}
		case EOp::Copy:
			return Operands(2) && Skip(1);
		case EOp::Zero:
		case EOp::BoolFalse:
		case EOp::BoolTrue:
		case EOp::Increment:
		case EOp::Decrement:
		case EOp::ArrayReset:
		case EOp::ArrayReverse:
		case EOp::Traits:
			return Operands(1);
		case EOp::BeginBlock:
		case EOp::ArrayNum:
		case EOp::ArraySetNum:
		case EOp::ArrayRemove:
		case EOp::ArrayAppend:
		case EOp::ArrayClone:
		case EOp::ArrayUnion:
			return Operands(2);
		case EOp::Equals:
		case EOp::NotEquals:
		case EOp::ArrayGet:
		case EOp::ArraySet:
		case EOp::ArrayAdd:
		case EOp::ArrayInsert:
		case EOp::ArrayDifference:
		case EOp::ArrayIntersection:
			return Operands(3);
		case EOp::ArrayFind:
			return Operands(4);
		case EOp::ArrayIterator:
			return Operands(6);
		default:
			return false;
		}
	}

	bool Code()
	{
		int32 Functions, Instructions, Entries, Branches;
		if (!Skip(4) || !Paths() || !Count(Functions))
		{
			return false;
		}
		for (int32 I = 0; I < Functions; ++I)
		{
			if (!Name())
			{
				return false;
			}
		}
		if (!Count(Instructions, MaxInstructions))
		{
			return false;
		}
		for (int32 I = 0; I < Instructions; ++I)
		{
			if (!Instruction(I, Instructions, Functions))
			{
				return false;
			}
		}
		if (!Count(Entries))
		{
			return false;
		}
		for (int32 I = 0; I < Entries; ++I)
		{
			if (!String())
			{
				return false;
			}
		}
		if (!Count(Branches, MaxInstructions) || HighestBranch >= Branches)
		{
			return false;
		}
		for (int32 I = 0; I < Branches; ++I)
		{
			int32 Owner, First, Last;
			if (!Word(I) || !String() || !Count(Owner, Instructions - 1) || !Skip(4) ||
			    !Count(First, Instructions - 1) || !Count(Last, Instructions - 1) || Last < First)
			{
				return false;
			}
		}
		return Name() && Name();
	}

	bool Parameters()
	{
		int32 CountParams, DebugRegisters;
		if (!Count(CountParams))
		{
			return false;
		}
		for (int32 I = 0; I < CountParams; ++I)
		{
			uint8 Type;
			int32 Index;
			if (!Read(Type) || Type > 1 || !Name() || !Count(Index) || !String() || !Name())
			{
				return false;
			}
		}
		if (!Count(DebugRegisters))
		{
			return false;
		}
		for (int32 I = 0; I < DebugRegisters; ++I)
		{
			int32 Destinations;
			if (!Operands(1) || !Count(Destinations) || !Operands(Destinations))
			{
				return false;
			}
		}
		return true;
	}

	bool BagProperty()
	{
		uint8 Type, Nesting;
		if ((!Symbol(ERelocation::Object, 4) && !Word(0)) || !Skip(16) || !Name() || !Read(Type) || !Type ||
		    Type >= 18 || !Read(Nesting) || Nesting > 2)
		{
			return false;
		}
		for (int32 I = 0; I < Nesting; ++I)
		{
			uint8 Container;
			if (!Read(Container) || (Container != 1 && Container != 2))
			{
				return false;
			}
		}
		// Cooked descriptors omit editor metadata.
		return Word(0);
	}

	bool Memory(uint8 Expected, TFunctionRef<bool(int32, int32)> CheckFields)
	{
		int32 Present;
		if (!Count(Present, 1))
		{
			return false;
		}
		if (Present)
		{
			int32 Properties, Size;
			if (!Count(Properties))
			{
				return false;
			}
			for (int32 I = 0; I < Properties; ++I)
			{
				if (!BagProperty())
				{
					return false;
				}
			}
			if (!Count(Size, Source.Data.Num()) || Size > Source.Data.Num() - Pos || !CheckFields(Pos, Pos + Size))
			{
				return false;
			}
			Pos += Size;
			while (Source.Relocations.IsValidIndex(Next) && Source.Relocations[Next].Offset < Pos)
			{
				++Next;
			}
		}
		uint8 Kind;
		return Read(Kind) && (Kind == Expected || (!Present && Kind == 4)) && Paths();
	}
};
} // namespace

bool Inspect(const FPortablePackage& Package, const FPortableExport& Object, ERecord Kind,
             TFunctionRef<bool(int32, int32)> CheckFields, FString& Error)
{
	const bool bHierarchy = Kind == ERecord::Hierarchy;
	const FGuid Guid = bHierarchy ? FGuid(0xA7820CFB, 0x20A74359, 0x8C542C14, 0x9623CF50)
	                              : FGuid(0xDC49959B, 0x53C04DE7, 0x9156EA88, 0x5E7C5D39);
	const auto* RigVersion =
	    Package.CustomVersions.FindByPredicate([&](const FPortableVersion& Entry) { return Entry.Key == Guid; });
	if (Kind == ERecord::None || Object.ScriptStart || Object.ScriptEnd || !RigVersion || RigVersion->Version < 0 ||
	    Object.Outer <= 0 || Object.Data.Num() > MaxProgramBytes)
	{
		Error = TEXT("Missing rig owner, custom version or native export bounds.");
		return false;
	}

	FReader Reader{Object};
	const bool Valid = bHierarchy ? Reader.Hierarchy(RigVersion->Version)
	                              : Reader.Code() && Reader.Parameters() && Reader.Memory(1, CheckFields) &&
	                                    Reader.Memory(0, CheckFields) && Reader.Memory(3, CheckFields);
	if (!Valid || !Reader.End())
	{
		Error = FString::Printf(TEXT("Invalid native %s stream at export byte %d."),
		                        bHierarchy ? TEXT("rig hierarchy") : TEXT("RigVM"), Reader.Pos);
		return false;
	}
	return true;
}
} // namespace ModContent::RigValidation
