// Copyright (c) 2026 Nelaric Contributors
/** @file ModPerPlatformCompiler.cpp
 * @brief Captures scalar alternatives from reflected author data and rebases portable export offsets.
 */
#include "ModPerPlatformCompiler.h"

#include "ModPerPlatformProperty.h"

#include "Engine/DataTable.h"
#include "HAL/PlatformProperties.h"
#include "Serialization/MemoryWriter.h"
#include "UObject/PerPlatformProperties.h"
#include "UObject/UnrealType.h"

namespace Mod::Editor
{
namespace
{
using namespace ModContent;
namespace Scalar = ModContent::PerPlatform;

/// Multiple array elements or table rows can share a reflected field. Only values corresponding
/// to complete, ordered sets of serialized occurrences are safe to substitute.
struct FFieldValues
{
	TArray<const void*> Sources;
	int32 Next = 0;
	bool bHasOverrides = false;
};

using FValueMap = TMap<const FStructProperty*, FFieldValues>;

/// A fixed-width value becomes a resource marker only after the engine has measured the complete tag.
struct FReplacement
{
	int32 Start;
	int32 Size;
	int32 Resource;
};

void GatherValues(FValueMap& Fields, const UStruct* Type, const void* Instance)
{
	for (TPropertyValueIterator<FStructProperty> It(Type, Instance); It; ++It)
	{
		if (FFieldValues* Values = Fields.Find(It.Key()))
		{
			Values->Sources.Add(It.Value());
			It.SkipRecursiveProperty();
		}
	}
}

template <typename T> void EncodeAlternatives(const void* Address, Scalar::EType Type, FResourceSlot& Slot)
{
	const T& Property = *static_cast<const T*>(Address);
	if (Property.PerPlatform.IsEmpty())
	{
		return;
	}
	Slot.Kind = Scalar::Kind;
	Slot.Version = Scalar::Version;
	FMemoryWriter Writer(Slot.Input, true);
	uint8 Tag = static_cast<uint8>(Type);
	Writer << Tag;
	for (const Scalar::FTarget& Target : Scalar::Targets)
	{
		// UE applies exact platform, platform group, then default. No other target SDK is consulted.
		auto Value = Property.GetValueForPlatform(FName(Target.IniName));
		Writer << Value;
	}
}

// Return the width of the complete cooked field including its cooked flag. Even when there
// are no overrides a shared array scope must still advance past the element's native bytes.
int32 EncodeValue(const UScriptStruct* Type, const void* Address, FResourceSlot& Slot)
{
	if (Type == FPerPlatformInt::StaticStruct())
	{
		EncodeAlternatives<FPerPlatformInt>(Address, Scalar::EType::Int, Slot);
	}
	else if (Type == FPerPlatformFloat::StaticStruct())
	{
		EncodeAlternatives<FPerPlatformFloat>(Address, Scalar::EType::Float, Slot);
	}
	else if (Type == FPerPlatformBool::StaticStruct())
	{
		EncodeAlternatives<FPerPlatformBool>(Address, Scalar::EType::Bool, Slot);
	}
	else if (Type == FPerPlatformFrameRate::StaticStruct())
	{
		EncodeAlternatives<FPerPlatformFrameRate>(Address, Scalar::EType::FrameRate, Slot);
		return 12;
	}
	else
	{
		return 0;
	}
	return 8;
}

bool CaptureRange(const FPlatformPropertyRange& Range, FFieldValues& Values, const FPortableExport& Export,
                  FPortablePackage& Package, int64& RemainingBytes, TArray<FReplacement>& Changes)
{
	static const FName LocalPlatform(FPlatformProperties::IniPlatformName());
	for (int32 Position = Range.Start; Position < Range.End;)
	{
		if (!Values.Sources.IsValidIndex(Values.Next))
		{
			return false;
		}
		FResourceSlot Slot;
		const int32 Size = EncodeValue(Range.Property->Struct, Values.Sources[Values.Next++], Slot);
		const uint8* Native = Export.Data.GetData() + Position;
		if (!Size || Size > Range.End - Position || FPlatformMemory::ReadUnaligned<uint32>(Native) != 1)
		{
			return false;
		}
		if (!Slot.Input.IsEmpty())
		{
			if (Scalar::NativeSize(Slot) != Size)
			{
				return false;
			}
			Values.bHasOverrides = true;
			const int32 Width = Size - 4;
			bool bVaries = false;
			bool bMatchedLocal = false;
			int32 Offset = 1;
			for (const Scalar::FTarget& Target : Scalar::Targets)
			{
				const bool bEqual = !FMemory::Memcmp(Slot.Input.GetData() + Offset, Native + 4, Width);
				if (FName(Target.IniName) == LocalPlatform)
				{
					bMatchedLocal = bEqual;
				}
				bVaries |= !bEqual;
				Offset += Width;
			}
			if (!bMatchedLocal)
			{
				return false;
			}
			if (bVaries)
			{
				// The final graph replaces Size existing bytes by a marker and the matrix.
				const int32 Extra = Slot.Input.Num() + 1 - Size;
				if (Extra > RemainingBytes)
				{
					return false;
				}
				RemainingBytes -= Extra;
				Changes.Add(FReplacement{Position, Size, Package.Resources.Add(MoveTemp(Slot))});
			}
		}
		Position += Size;
	}
	return true;
}

// The archive already measured native tag and enclosing struct sizes. Retain them verbatim,
// shift only portable offsets and restore each span to its original width during specialization.
bool CompactFields(FPortableExport& Export, TConstArrayView<FReplacement> Changes)
{
	if (Changes.IsEmpty())
	{
		return true;
	}
	const int32 ScriptStart = Export.ScriptStart;
	const int32 ScriptEnd = Export.ScriptEnd;
	TArray<FRelocation> Relocations;
	Relocations.Reserve(Export.Relocations.Num() + Changes.Num());
	int32 FixupIndex = 0;
	int32 Read = 0;
	int32 Write = 0;
	uint8* Bytes = Export.Data.GetData();
	for (const FReplacement& Change : Changes)
	{
		const int32 End = Change.Start + Change.Size;
		if ((Change.Start < ScriptStart && ScriptStart < End) || (Change.Start < ScriptEnd && ScriptEnd < End))
		{
			return false;
		}
		while (FixupIndex < Export.Relocations.Num() && Export.Relocations[FixupIndex].Offset < End)
		{
			FRelocation Fixup = Export.Relocations[FixupIndex++];
			const int32 Width = Fixup.Kind == ERelocation::Name ? 8 : Fixup.Kind == ERelocation::Object ? 4 : 1;
			if (Fixup.Offset + Width > Change.Start)
			{
				return false;
			}
			Fixup.Offset -= Read - Write;
			Relocations.Add(Fixup);
		}
		const int32 Unchanged = Change.Start - Read;
		FMemory::Memmove(Bytes + Write, Bytes + Read, Unchanged);
		Write += Unchanged;
		Relocations.Add(FRelocation{Write, ERelocation::Resource, Change.Resource, 0});
		Bytes[Write++] = 0;
		Read = End;
		Export.ScriptStart -= End <= ScriptStart ? Change.Size - 1 : 0;
		Export.ScriptEnd -= End <= ScriptEnd ? Change.Size - 1 : 0;
	}
	while (FixupIndex < Export.Relocations.Num())
	{
		FRelocation Fixup = Export.Relocations[FixupIndex++];
		Fixup.Offset -= Read - Write;
		Relocations.Add(Fixup);
	}
	FMemory::Memmove(Bytes + Write, Bytes + Read, Export.Data.Num() - Read);
	Export.Data.SetNum(Export.Data.Num() - Read + Write, EAllowShrinking::No);
	Export.Relocations = MoveTemp(Relocations);
	return true;
}
} // namespace

bool IsPlatformProperty(const FStructProperty& Property)
{
	const UScriptStruct* Struct = Property.Struct;
	return Struct == FPerPlatformInt::StaticStruct() || Struct == FPerPlatformFloat::StaticStruct() ||
	       Struct == FPerPlatformBool::StaticStruct() || Struct == FPerPlatformFrameRate::StaticStruct();
}

bool CompilePlatformProperties(const UObject& Owner, TConstArrayView<FPlatformPropertyRange> Ranges,
                               ModContent::FPortableExport& Export, ModContent::FPortablePackage& Package,
                               int64& RemainingBytes, FString& Error)
{
	if (Ranges.IsEmpty())
	{
		return true;
	}
	FValueMap Fields;
	int32 PreviousEnd = 0;
	for (const auto& Range : Ranges)
	{
		if (Range.Start < PreviousEnd || Range.End < Range.Start || Range.End > Export.Data.Num())
		{
			Error = TEXT("Overlapping or incomplete per-platform property ranges in ") + Owner.GetPathName();
			return false;
		}
		PreviousEnd = Range.End;
		Fields.FindOrAdd(Range.Property);
	}

	GatherValues(Fields, Owner.GetClass(), &Owner);
	// Data table row storage is owned by the table but is outside its reflected object properties.
	if (const UDataTable* Table = Cast<UDataTable>(&Owner); Table && Table->GetRowStruct())
	{
		for (const auto& Row : Table->GetRowMap())
		{
			GatherValues(Fields, Table->GetRowStruct(), Row.Value);
		}
	}
	TArray<FReplacement> Changes;
	for (const auto& Range : Ranges)
	{
		if (!CaptureRange(Range, Fields.FindChecked(Range.Property), Export, Package, RemainingBytes, Changes))
		{
			Error = TEXT("Cannot reconcile the native per-platform value of ") + Range.Property->GetName() +
			        TEXT(" in ") + Owner.GetPathName();
			return false;
		}
	}
	for (const auto& Pair : Fields)
	{
		if (Pair.Value.bHasOverrides && Pair.Value.Next != Pair.Value.Sources.Num())
		{
			Error = TEXT("Ambiguous repeated per-platform property ") + Pair.Key->GetName() + TEXT(" in ") +
			        Owner.GetPathName();
			return false;
		}
	}
	if (!CompactFields(Export, Changes))
	{
		Error = TEXT("Per-platform value overlaps another export symbol in ") + Owner.GetPathName();
		return false;
	}
	return true;
}
} // namespace Mod::Editor
