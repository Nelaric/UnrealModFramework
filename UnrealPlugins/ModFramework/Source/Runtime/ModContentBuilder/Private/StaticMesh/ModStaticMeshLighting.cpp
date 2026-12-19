// Copyright (c) 2026 Nelaric Contributors
/** @file ModStaticMeshLighting.cpp
 * @brief Specializes portable Lumen frames and signed distance bricks for
 * the active renderer.
 */
#include "ModStaticMeshResources.h"

#include "ModStaticMeshFormat.h"

namespace ModContent::StaticMeshBuilder
{
using namespace StaticMeshIR;

static bool BuildCards(FArchive& In, FArchive& Native, bool bSupported)
{
	uint8 Present = 0;
	In << Present;
	if (In.IsError() || Present > 1)
	{
		return false;
	}
	if (bSupported)
	{
		bool bAvailable = Present != 0;
		Native << bAvailable;
	}
	if (!Present)
	{
		return true;
	}
	FBox Bounds(ForceInit);
	uint8 TwoSided = 0;
	int32 Count = 0;
	In << Bounds << TwoSided << Count;
	if (In.IsError() || TwoSided > 1 || Bounds.IsValid != 1 || Bounds.ContainsNaN() || Bounds.GetSize().GetMin() < 0 ||
	    Count <= 0 || Count > MaxSections || int64(Count) * 61 > In.TotalSize() - In.Tell())
	{
		return false;
	}
	if (bSupported)
	{
		bool bTwoSided = TwoSided != 0;
		Native << Bounds << bTwoSided << Count;
	}
	for (int32 Id = 0; Id < Count; ++Id)
	{
		FCard Card;
		if (!Card.Serialize(In))
		{
			return false;
		}
		if (bSupported)
		{
			Native << Card.X << Card.Y << Card.Z << Card.Origin << Card.Extent << Card.Direction;
		}
	}
	return !Native.IsError();
}

static bool BuildMips(FArchive& In, FArchive& Native, bool bSupported)
{
	// UE 5.6 uses a fixed three-level field pyramid. The final level is always resident.
	constexpr int32 NumLevels = 3;
	TArray<uint8> Streamed;
	TArray<uint8> Resident;
	FIntVector Base(ForceInit);
	for (int32 Id = 0; Id < NumLevels; ++Id)
	{
		FFieldMip Mip;
		if (!Mip.Serialize(In))
		{
			return false;
		}
		if (Id == 0)
		{
			Base = Mip.Dimensions;
		}
		else if (Mip.Dimensions != FIntVector::DivideAndRoundUp(Base, 1 << Id))
		{
			return false;
		}
		if (!bSupported)
		{
			continue;
		}

		const bool bResident = Id == NumLevels - 1;
		TArray<uint8>& Storage = bResident ? Resident : Streamed;
		uint32 Offset = Storage.Num();
		Storage.Append(reinterpret_cast<const uint8*>(Mip.Cells.GetData()), Mip.Cells.Num() * sizeof(uint32));
		Storage.Append(Mip.Samples);
		int32 Count = Mip.Samples.Num() / FFieldMip::BrickBytes;
		uint32 Size = bResident ? 0 : Storage.Num() - Offset;
		Native << Mip.Dimensions << Count << Mip.Scale << Mip.Add << Mip.DistanceScaleBias << Offset << Size;
	}
	if (bSupported)
	{
		Native << Resident;
		WriteInlineBytes(Native, Streamed);
	}
	return !Native.IsError();
}

static bool BuildField(FArchive& In, FArchive& Native, bool bSupported)
{
	uint8 Present = 0;
	In << Present;
	if (In.IsError() || Present > 1)
	{
		return false;
	}
	if (bSupported)
	{
		bool bAvailable = Present != 0;
		Native << bAvailable;
	}
	if (!Present)
	{
		return true;
	}
	FBox3f Bounds(ForceInit);
	uint8 TwoSided = 0;
	In << Bounds << TwoSided;
	if (In.IsError() || TwoSided > 1 || Bounds.IsValid != 1 || Bounds.ContainsNaN() || Bounds.GetSize().GetMin() <= 0)
	{
		return false;
	}
	if (bSupported)
	{
		bool bTwoSided = TwoSided != 0;
		Native << Bounds << bTwoSided;
	}
	return BuildMips(In, Native, bSupported);
}

bool BuildLighting(FArchive& Source, FArchive& Native, int32 LodCount, const FModPlatformProfile& Profile,
                   FString& Error)
{
	// Consume and validate every record even when the host will strip that feature.
	WriteStripFlags(Native, Profile.bLumen ? 0 : 2);
	for (int32 Id = 0; Id < LodCount; ++Id)
	{
		if (!BuildCards(Source, Native, Profile.bLumen))
		{
			Error = TEXT("Invalid static mesh Lumen card configuration.");
			return false;
		}
	}
	WriteStripFlags(Native, Profile.bDistanceFields ? 0 : 1);
	for (int32 Id = 0; Id < LodCount; ++Id)
	{
		if (!BuildField(Source, Native, Profile.bDistanceFields))
		{
			Error = TEXT("Invalid static mesh distance field bounds or sparse brick indices.");
			return false;
		}
	}
	return true;
}
} // namespace ModContent::StaticMeshBuilder
