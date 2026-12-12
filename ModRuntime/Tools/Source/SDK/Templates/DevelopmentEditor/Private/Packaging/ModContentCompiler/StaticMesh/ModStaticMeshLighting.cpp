// Copyright (c) 2026 Nelaric Contributors
/** @file ModStaticMeshLighting.cpp
 * @brief Converts editor surface cards and signed distance samples to relocatable records.
 */
#include "ModStaticMeshLighting.h"

#include "ModStaticMeshFormat.h"
#include "DistanceFieldAtlas.h"
#include "MeshCardBuild.h"
#include "Misc/ScopeExit.h"
#include "StaticMeshResources.h"

namespace Mod::Editor::StaticMeshCompiler
{
using namespace ModContent::StaticMeshIR;

void FinishMeshLighting(UStaticMesh& Mesh)
{
	if (GDistanceFieldAsyncQueue)
	{
		GDistanceFieldAsyncQueue->BlockUntilBuildComplete(&Mesh, false);
	}
	if (GCardRepresentationAsyncQueue)
	{
		GCardRepresentationAsyncQueue->BlockUntilBuildComplete(&Mesh, false);
	}
}

static bool GatherCards(FArchive& Ar, const FCardRepresentationData* Data)
{
	uint8 Present = Data && !Data->MeshCardsBuildData.CardBuildData.IsEmpty();
	Ar << Present;
	if (!Present)
	{
		return !Ar.IsError();
	}
	const FMeshCardsBuildData& Source = Data->MeshCardsBuildData;
	FBox Bounds = Source.Bounds;
	uint8 TwoSided = Source.bMostlyTwoSided;
	int32 Count = Source.CardBuildData.Num();
	if (Count > MaxSections || Source.ContainsNaN() || !Bounds.IsValid || int64(Count) * 61 + 54 > MaxBytes - Ar.Tell())
	{
		return false;
	}
	Ar << Bounds << TwoSided << Count;
	for (const FLumenCardBuildData& Item : Source.CardBuildData)
	{
		FCard Card{Item.OBB.Origin, Item.OBB.AxisX,  Item.OBB.AxisY,
		           Item.OBB.AxisZ,  Item.OBB.Extent, Item.AxisAlignedDirectionIndex};
		if (!Card.Serialize(Ar))
		{
			return false;
		}
	}
	return !Ar.IsError();
}

static bool GatherMip(FArchive& Ar, const FSparseDistanceFieldMip& Mip, TConstArrayView<uint8> Bytes)
{
	const FIntVector Extent = Mip.IndirectionDimensions;
	if (Extent.GetMin() < 1 || Extent.GetMax() > 1024 || Mip.NumDistanceFieldBricks < 0)
	{
		return false;
	}
	const int64 Count = int64(Extent.X) * Extent.Y * Extent.Z;
	const int64 Samples = int64(Mip.NumDistanceFieldBricks) * FFieldMip::BrickBytes;
	if (Count * 4 + Samples != Bytes.Num() || Bytes.Num() > MaxBytes - Ar.Tell())
	{
		return false;
	}
	FFieldMip Portable;
	Portable.Dimensions = Extent;
	Portable.Scale = Mip.VolumeToVirtualUVScale;
	Portable.Add = Mip.VolumeToVirtualUVAdd;
	Portable.DistanceScaleBias = Mip.DistanceFieldToVolumeScaleBias;
	Portable.Cells.SetNumUninitialized(static_cast<int32>(Count));
	FMemory::Memcpy(Portable.Cells.GetData(), Bytes.GetData(), Count * 4);
	Portable.Samples.Append(Bytes.GetData() + Count * 4, static_cast<int32>(Samples));
	return Portable.Serialize(Ar);
}

static bool GatherField(FArchive& Ar, const FDistanceFieldVolumeData* Field)
{
	uint8 Present = Field && Field->IsValid();
	Ar << Present;
	if (!Present)
	{
		return !Ar.IsError();
	}
	static_assert(DistanceField::NumMips == 3 && DistanceField::BrickSize == 8 &&
	              DistanceField::DistanceFieldFormat == PF_G8);
	const int64 Size = Field->StreamableMips.GetBulkDataSize();
	if (Field->bAsyncBuilding || Size <= 0 || Size > MaxBytes - Ar.Tell() ||
	    Field->LocalSpaceMeshBounds.ContainsNaN() || !Field->LocalSpaceMeshBounds.IsValid)
	{
		return false;
	}
	FBox3f Bounds = Field->LocalSpaceMeshBounds;
	uint8 TwoSided = Field->bMostlyTwoSided;
	Ar << Bounds << TwoSided;
	const uint8* Samples = static_cast<const uint8*>(Field->StreamableMips.LockReadOnly());
	ON_SCOPE_EXIT
	{
		Field->StreamableMips.Unlock();
	};
	if (!Samples)
	{
		return false;
	}
	for (int32 Id = 0; Id < DistanceField::NumMips - 1; ++Id)
	{
		const FSparseDistanceFieldMip& Mip = Field->Mips[Id];
		if (int64(Mip.BulkOffset) + Mip.BulkSize > Size ||
		    !GatherMip(Ar, Mip, MakeArrayView(Samples + Mip.BulkOffset, static_cast<int32>(Mip.BulkSize))))
		{
			return false;
		}
	}
	return GatherMip(Ar, Field->Mips[DistanceField::NumMips - 1], Field->AlwaysLoadedMip);
}

bool GatherMeshLighting(const FStaticMeshRenderData& Data, FArchive& Ar, FString& Error)
{
	for (const FStaticMeshLODResources& Lod : Data.LODResources)
	{
		if (!GatherCards(Ar, Lod.CardRepresentationData))
		{
			Error = TEXT("Invalid or oversized static mesh surface cards.");
			return false;
		}
	}
	for (const FStaticMeshLODResources& Lod : Data.LODResources)
	{
		if (!GatherField(Ar, Lod.DistanceFieldData))
		{
			Error = TEXT("Cannot collect the static mesh distance field samples.");
			return false;
		}
	}
	if (Ar.IsError() || Ar.Tell() > MaxBytes)
	{
		Error = TEXT("The static mesh exceeds the portable mesh size limit.");
		return false;
	}
	return true;
}
} // namespace Mod::Editor::StaticMeshCompiler
