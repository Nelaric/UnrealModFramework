// Copyright (c) 2026 Nelaric Contributors
/** @file ModNiagaraProgram.cpp
 * @brief Canonical GPU bindings shared by the editor and cooked runtime.
 */
#include "Niagara/ModNiagaraProgram.h"

#include "Misc/PackageName.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/StructuredArchiveAdapters.h"
#include "UObject/EnumProperty.h"
#include "UObject/ObjectPtr.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UnrealType.h"

namespace ModContent::NiagaraIR
{
namespace
{
constexpr int32 GraphHashSize = 20;
constexpr int32 MaxInputSize = 4 * NAME_SIZE + 64;
constexpr int32 MaxLayoutSize = 4 * 1024 * 1024;

bool ObjectPart(const FString& Value)
{
	if (Value.IsEmpty() || Value == TEXT("None"))
	{
		return false;
	}
	for (TCHAR Character : Value)
	{
		if (Character < 32 || Character == 127 || Character == '\\' ||
		    FCString::Strchr(INVALID_OBJECTNAME_CHARACTERS, Character))
		{
			return false;
		}
	}
	return true;
}

bool Valid(const FProgram& Program)
{
	const FString& Owner = Program.Owner;
	const FString& Script = Program.Script;
	FString Package, Asset;
	if (Owner.Len() >= NAME_SIZE || Script.Len() >= NAME_SIZE || FCString::Strlen(*Owner) != Owner.Len() ||
	    FCString::Strlen(*Script) != Script.Len() || !Owner.Equals(Owner.ToLower(), ESearchCase::CaseSensitive) ||
	    !Script.Equals(Script.ToLower(), ESearchCase::CaseSensitive) || !Owner.Split(TEXT("."), &Package, &Asset) ||
	    !FPackageName::IsValidTextForLongPackageName(Package) || !Package.EndsWith(TEXT("/") + Asset) ||
	    !ObjectPart(Asset) || !Program.CompilerVersion.IsValid() || Program.BaseHash.Num() != GraphHashSize ||
	    FMemory::MemIsZero(Program.BaseHash.GetData(), GraphHashSize) || Program.Bindings.IsZero())
	{
		return false;
	}
	TArray<FString> Parts;
	Script.ParseIntoArray(Parts, TEXT("."), false);
	if (Parts.IsEmpty() || Parts.Num() > 128)
	{
		return false;
	}
	for (const FString& Part : Parts)
	{
		if (!ObjectPart(Part))
		{
			return false;
		}
	}
	return true;
}

void Transfer(FArchive& Ar, FProgram& Program)
{
	Ar << Program.Owner << Program.Script << Program.CompilerVersion;
	Ar.Serialize(Program.BaseHash.GetData(), GraphHashSize);
	Ar << Program.Bindings;
}

TArray<uint8> Encode(FProgram& Program)
{
	TArray<uint8> Result;
	FMemoryWriter Writer(Result, true);
	Transfer(Writer, Program);
	return Result;
}

// Niagara's native field serializers include non-reflected function
// specifiers. Retain those bytes, folding FNames and object paths to
// avoid process-local indices and display-case differences.
class FLayoutWriter final : public FMemoryWriter
{
public:
	explicit FLayoutWriter(TArray<uint8>& Target) : FMemoryWriter(Target, true)
	{
		SetFilterEditorOnly(true);
		ArNoDelta = true;
	}

	void Serialize(void* Data, int64 Count) override
	{
		if (IsError() || Count < 0 || Tell() < 0 || Tell() > MaxLayoutSize - Count)
		{
			SetError();
			return;
		}
		FMemoryWriter::Serialize(Data, Count);
	}

	using FMemoryWriter::operator<<;

	FArchive& operator<<(FName& Value) override
	{
		FString Text = Value.ToString().ToLower();
		return *this << Text;
	}

	FArchive& operator<<(UObject*& Value) override
	{
		FString Text = Value ? Value->GetPathName().ToLower() : FString();
		return *this << Text;
	}

	FArchive& operator<<(FObjectPtr& Value) override
	{
		UObject* Object = Value.Get();
		return *this << Object;
	}

	FArchive& operator<<(FSoftObjectPath& Value) override
	{
		FString Text = Value.ToString().ToLower();
		return *this << Text;
	}

	bool Record(const UStruct& Type, void* Data, FName Key)
	{
		const FProperty* Field = FindFProperty<FProperty>(&Type, Key);
		if (!Field || Field->ArrayDim != 1 || Field->HasAnyPropertyFlags(CPF_EditorOnly | CPF_Transient))
		{
			return false;
		}
		FStructuredArchiveFromArchive Adapter(*this);
		Field->SerializeItem(Adapter.GetSlot(), Field->ContainerPtrToValuePtr<void>(Data), nullptr);
		return !IsError();
	}
};

bool Identity(const UStruct& Type, void* Data, FProgram& Program)
{
	const auto* Version = FindFProperty<FStructProperty>(&Type, TEXT("CompilerVersionID"));
	const auto* Hash = FindFProperty<FStructProperty>(&Type, TEXT("BaseScriptCompileHash"));
	if (!Version || Version->Struct != TBaseStructure<FGuid>::Get() || !Hash)
	{
		return false;
	}
	Program.CompilerVersion = *Version->ContainerPtrToValuePtr<FGuid>(Data);
	const auto* Field = FindFProperty<FArrayProperty>(Hash->Struct, TEXT("DataHash"));
	if (!Field || !CastField<FByteProperty>(Field->Inner))
	{
		return false;
	}
	FScriptArrayHelper Value(Field, Field->ContainerPtrToValuePtr<void>(Hash->ContainerPtrToValuePtr<void>(Data)));
	if (Value.Num() != GraphHashSize)
	{
		return false;
	}
	Program.BaseHash.Append(Value.GetRawPtr(), GraphHashSize);
	return true;
}

FString EnumValue(const FEnumProperty* Field, const void* Address)
{
	if (!Field || !Address || !Field->GetEnum() || !Field->GetUnderlyingProperty())
	{
		return {};
	}
	const uint64 Value = Field->GetUnderlyingProperty()->GetUnsignedIntPropertyValue(Address);
	return Field->GetEnum()->GetNameStringByValue(int64(Value));
}

bool Bindings(UObject& Object, FProgram& Program)
{
	const UClass* Type = Object.GetClass();
	const auto* Usage = FindFProperty<FEnumProperty>(Type, TEXT("Usage"));
	const auto* Id = FindFProperty<FStructProperty>(Type, TEXT("CachedScriptVMId"));
	const auto* VM = FindFProperty<FStructProperty>(Type, TEXT("CachedScriptVM"));
	if (!Usage || EnumValue(Usage, Usage->ContainerPtrToValuePtr<void>(&Object)) != TEXT("ParticleGPUComputeScript") ||
	    !Id || !VM)
	{
		return false;
	}
	void* Compiled = VM->ContainerPtrToValuePtr<void>(&Object);
	const auto* State = FindFProperty<FEnumProperty>(VM->Struct, TEXT("LastCompileStatus"));
	const FString Status = State ? EnumValue(State, State->ContainerPtrToValuePtr<void>(Compiled)) : FString();
	if (Status != TEXT("NCS_UpToDate") && Status != TEXT("NCS_UpToDateWithWarnings") &&
	    Status != TEXT("NCS_ComputeUpToDateWithWarnings"))
	{
		return false;
	}
	void* Compilation = Id->ContainerPtrToValuePtr<void>(&Object);
	TArray<uint8> Data;
	FLayoutWriter Writer(Data);
	if (!Identity(*Id->Struct, Compilation, Program) ||
	    !Writer.Record(*Id->Struct, Compilation, TEXT("InterpolatedSpawnMode")))
	{
		return false;
	}

	// Select the actual shader inputs, never the transient VM optimizer,
	// debug output, mutable execution values or the editor's HLSL.
	for (const TCHAR* Key : {TEXT("NumUserPtrs"), TEXT("Attributes"), TEXT("UObjectInfos"), TEXT("DataInterfaceInfo"),
	                         TEXT("ReadDataSets"), TEXT("WriteDataSets"), TEXT("ShaderScriptParametersMetadata"),
	                         TEXT("SimulationStageMetaData")})
	{
		if (!Writer.Record(*VM->Struct, Compiled, Key))
		{
			return false;
		}
	}
	Program.Bindings = FIoHash::HashBuffer(Data.GetData(), Data.Num());
	return true;
}
} // namespace

bool Decode(TConstArrayView<uint8> Input, FProgram& Out)
{
	if (Input.IsEmpty() || Input.Num() > MaxInputSize)
	{
		return false;
	}
	FMemoryReaderView Reader(Input, true);
	Reader.ArMaxSerializeSize = NAME_SIZE;
	FProgram Program;
	Program.BaseHash.SetNumZeroed(GraphHashSize);
	Transfer(Reader, Program);
	if (Reader.IsError() || Reader.Tell() != Input.Num() || !Valid(Program))
	{
		return false;
	}
	const TArray<uint8> Canonical = Encode(Program);
	if (Canonical.Num() != Input.Num() || FMemory::Memcmp(Canonical.GetData(), Input.GetData(), Input.Num()))
	{
		return false;
	}
	Out = MoveTemp(Program);
	return true;
}

namespace
{
bool Equivalent(const FProgram& A, const FProgram& B)
{
	return A.CompilerVersion == B.CompilerVersion && A.BaseHash == B.BaseHash && A.Bindings == B.Bindings;
}

bool SameNames(const FProgram& Local, const FProgram& Host)
{
	FString Package, Asset;
	return Local.Script == Host.Script && Local.Owner.Split(TEXT("."), &Package, &Asset) &&
	       Host.Owner.EndsWith(TEXT(".") + Asset);
}
} // namespace

bool Link(TConstArrayView<uint8> Local, TConstArrayView<uint8> Host, FResourceSlot& Out)
{
	FProgram Source, Template;
	if (!Decode(Local, Source) || !Decode(Host, Template) || !Equivalent(Source, Template))
	{
		return false;
	}
	FResourceSlot Slot;
	Slot.Kind = TEXT("NiagaraGPU");
	Slot.Version = SameNames(Source, Template) ? 1 : 2;
	if (Slot.Version == 2)
	{
		int32 Size = Host.Num();
		FMemoryWriter Writer(Slot.Input, true);
		Writer << Size;
	}
	Slot.Input.Append(Host.GetData(), Host.Num());
	if (Slot.Version == 2)
	{
		Slot.Input.Append(Local.GetData(), Local.Num());
	}
	Out = MoveTemp(Slot);
	return true;
}

bool ReadImport(const FResourceSlot& Slot, FImport& Out)
{
	if (!Slot.Kind.Equals(TEXT("NiagaraGPU"), ESearchCase::CaseSensitive) || !Slot.Dependencies.IsEmpty() ||
	    (Slot.Version != 1 && Slot.Version != 2))
	{
		return false;
	}
	FImport Result;
	Result.Selector = MakeArrayView(Slot.Input);
	if (Slot.Version == 2)
	{
		FMemoryReader Reader(Slot.Input, true);
		int32 Count = 0;
		Reader << Count;
		if (Reader.IsError() || Count <= 0 || Count > MaxInputSize || Count >= Reader.TotalSize() - Reader.Tell())
		{
			return false;
		}
		const auto Data = MakeArrayView(Slot.Input).RightChop(int32(Reader.Tell()));
		Result.Selector = Data.Left(Count);
		if (!Decode(Data.RightChop(Count), Result.Local) || !Result.Local.Owner.StartsWith(TEXT("/mod_")))
		{
			return false;
		}
	}
	if (!Decode(Result.Selector, Result.Host) || Result.Host.Owner.StartsWith(TEXT("/mod_")) ||
	    Result.Host.Owner.StartsWith(TEXT("/game/")) || Result.Host.Owner.StartsWith(TEXT("/temp/")) ||
	    (Slot.Version == 2 && (!Equivalent(Result.Host, Result.Local) || SameNames(Result.Local, Result.Host))))
	{
		return false;
	}
	Out = MoveTemp(Result);
	return true;
}

bool Capture(UObject& System, UObject& ScriptObject, TArray<uint8>& Out)
{
	constexpr EObjectFlags Invalid =
	    RF_Transient | RF_ClassDefaultObject | RF_NeedLoad | RF_NeedPostLoad | RF_BeginDestroyed | RF_FinishDestroyed;
	if (!IsInGameThread() || !IsValid(&System) || !IsValid(&ScriptObject) || System.HasAnyFlags(Invalid) ||
	    ScriptObject.HasAnyFlags(Invalid) || !System.HasAnyFlags(RF_Public) || !System.IsAsset() ||
	    System.GetOuter() != System.GetOutermost() || ScriptObject.GetPackage() != System.GetPackage() ||
	    !ScriptObject.IsIn(&System) || System.GetClass()->GetPathName() != TEXT("/Script/Niagara.NiagaraSystem") ||
	    ScriptObject.GetClass()->GetPathName() != TEXT("/Script/Niagara.NiagaraScript"))
	{
		return false;
	}
	FProgram Program;
	Program.Owner = System.GetPathName().ToLower();
	Program.Script = ScriptObject.GetPathName(&System).ToLower();
	if (!Bindings(ScriptObject, Program) || !Valid(Program))
	{
		return false;
	}
	Out = Encode(Program);
	return true;
}
} // namespace ModContent::NiagaraIR
