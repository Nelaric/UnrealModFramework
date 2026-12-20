// Copyright (c) 2026 Nelaric Contributors
/** @file ModVectorFieldFormat.cpp
 * @brief Bounds static vector field inputs before linking their bulk data.
 */
#include "Niagara/ModVectorFieldFormat.h"

#include "Serialization/MemoryReader.h"

namespace ModContent::VectorField
{
void FGrid::Serialize(FArchive& Ar)
{
	Ar << Size.X << Size.Y << Size.Z << CPUAccess;
}

int32 FGrid::DataSize() const
{
	// The RHI uses a 16-bit depth. Checking all axes before multiplying
	// also keeps the volume product within 64 bits on every host.
	if (CPUAccess > 1 || Size.GetMin() <= 0 || Size.GetMax() > MAX_uint16)
	{
		return 0;
	}
	const int64 Bytes = int64(Size.X) * Size.Y * Size.Z * CellBytes;
	return Bytes <= MaxSectionSize - 4 * int64(sizeof(uint32)) ? int32(Bytes) : 0;
}

bool Read(const FResourceSlot& Slot, FGrid& Grid, TConstArrayView<uint8>& Samples)
{
	if (Slot.Version != Version || !Slot.Kind.Equals(Kind, ESearchCase::CaseSensitive) || !Slot.Dependencies.IsEmpty())
	{
		return false;
	}
	FMemoryReader Reader(Slot.Input, true);
	Grid.Serialize(Reader);
	const int32 Bytes = Grid.DataSize();
	if (Reader.IsError() || !Bytes || Reader.TotalSize() - Reader.Tell() != Bytes)
	{
		return false;
	}
	Samples = MakeArrayView(Slot.Input).Right(Bytes);
	return true;
}
} // namespace ModContent::VectorField
