// Copyright (c) 2026 Nelaric Contributors
/** @file ModExternalBulk.cpp
 * @brief Writes and validates compact native headers for external bytes.
 */
#include "ModExternalBulk.h"

#include "HAL/PlatformMemory.h"
#include "Serialization/BulkData.h"
#include "Serialization/MemoryWriter.h"

namespace ModContent
{
namespace ExternalBulk
{
constexpr uint32 Flags = BULKDATA_PayloadAtEndOfFile | BULKDATA_PayloadInSeperateFile |
                         BULKDATA_Force_NOT_InlinePayload | BULKDATA_NoOffsetFixUp;
constexpr int32 OffsetField = ExternalBulkHeaderSize - sizeof(int64);

// FMemoryWriter grows its buffer on demand. Limit each producer to its
// declared span and prevent a seek from overwriting a preceding chunk.
class FAppendWriter final : public FMemoryWriter
{
public:
	FAppendWriter(TArray<uint8>& Storage, int32 Size)
	    : FMemoryWriter(Storage, true, true), Limit(int64(Storage.Num()) + Size)
	{
	}

	void Serialize(void* Data, int64 Count) override
	{
		if (IsError() || Tell() != TotalSize() || Count < 0 || Count > Limit - Tell() || (!Data && Count))
		{
			SetError();
			return;
		}
		FMemoryWriter::Serialize(Data, Count);
	}

private:
	const int64 Limit;
};
} // namespace ExternalBulk

bool WriteExternalBulk(FArchive& Writer, FResourceArtifact& Artifact, int32 Size,
                       TFunctionRef<bool(FArchive&)> WriteData)
{
	const int32 Start = Artifact.Bytes.Num();
	const int32 Base = Artifact.Bulk.Num();
	if (Writer.IsError() || !Writer.IsSaving() || Writer.Tell() != Start || Size <= 0 ||
	    int64(Start) + ExternalBulkHeaderSize + Base + Size > MaxSectionSize ||
	    Artifact.BulkOffsets.Num() >= MaxResourceFixups - Artifact.Relocations.Num())
	{
		return false;
	}

	// Publish a descriptor only after the complete payload is available.
	ExternalBulk::FAppendWriter Payload(Artifact.Bulk, Size);
	if (!WriteData(Payload) || Payload.IsError() || Payload.Tell() != Base + Size || Artifact.Bulk.Num() != Base + Size)
	{
		Artifact.Bulk.SetNum(Base, EAllowShrinking::No);
		return false;
	}
	uint32 Flags = ExternalBulk::Flags;
	int64 LocalOffset = Base;
	Writer << Flags << Size << Size << LocalOffset;
	if (Writer.IsError() || Writer.Tell() != Start + ExternalBulkHeaderSize || Artifact.Bytes.Num() != Writer.Tell())
	{
		Artifact.Bulk.SetNum(Base, EAllowShrinking::No);
		Artifact.Bytes.SetNum(Start, EAllowShrinking::No);
		Writer.Seek(Start);
		return false;
	}
	Artifact.BulkOffsets.Add(Start + ExternalBulk::OffsetField);
	return true;
}

bool ValidateExternalBulk(const FResourceArtifact& Artifact)
{
	if (Artifact.Bytes.Num() > MaxSectionSize - Artifact.Bulk.Num() ||
	    Artifact.BulkOffsets.Num() > MaxResourceFixups - Artifact.Relocations.Num())
	{
		return false;
	}
	int32 Name = 0;
	int32 End = 0;
	int32 Consumed = 0;
	for (const int32 Position : Artifact.BulkOffsets)
	{
		if (Position < End + ExternalBulk::OffsetField || Position > Artifact.Bytes.Num() - 8)
		{
			return false;
		}
		const int32 Start = Position - ExternalBulk::OffsetField;
		End = Position + 8;
		// Advance once through the ordered name spans, including names
		// between successive descriptors in long streamed resources.
		while (Name < Artifact.Relocations.Num() && Artifact.Relocations[Name].Offset + 8 <= Start)
		{
			++Name;
		}
		if (Name < Artifact.Relocations.Num() && Artifact.Relocations[Name].Offset < End)
		{
			return false;
		}
		const uint8* Header = Artifact.Bytes.GetData() + Start;
		const int32 Size = FPlatformMemory::ReadUnaligned<int32>(Header + 4);
		if (FPlatformMemory::ReadUnaligned<uint32>(Header) != ExternalBulk::Flags || Size <= 0 ||
		    Size > Artifact.Bulk.Num() - Consumed || FPlatformMemory::ReadUnaligned<int32>(Header + 8) != Size ||
		    FPlatformMemory::ReadUnaligned<int64>(Header + ExternalBulk::OffsetField) != Consumed)
		{
			return false;
		}
		Consumed += Size;
	}
	return Consumed == Artifact.Bulk.Num();
}
} // namespace ModContent
