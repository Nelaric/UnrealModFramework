// Copyright (c) 2026 Nelaric Contributors
/** @file ModStaticMeshCompiler.cpp
 * @brief Resolves the editor's reduced geometry to typed vertex attributes and package symbols.
 */
#include "ModStaticMeshCompiler.h"

#include "ModStaticMeshFormat.h"
#include "ModStaticMeshLighting.h"
#include "ModStaticMeshNanite.h"
#include "AI/Navigation/NavCollisionBase.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshSocket.h"
#include "PhysicsEngine/BodySetup.h"
#include "Serialization/MemoryWriter.h"
#include "StaticMeshCompiler.h"
#include "StaticMeshResources.h"
#include "UObject/EditorObjectVersion.h"
#include "UObject/FortniteMainBranchObjectVersion.h"
#include "UObject/FrameworkObjectVersion.h"
#include "UObject/ReleaseObjectVersion.h"
#include "UObject/RenderingObjectVersion.h"
#include "UObject/UE5MainStreamObjectVersion.h"
#include "UObject/UE5ReleaseStreamObjectVersion.h"

namespace Mod::Editor
{
namespace StaticMeshCompiler
{
using namespace ModContent::StaticMeshIR;

static bool GatherSections(FArchive& Ar, const FHeader& Header, const FLod& Lod, const FStaticMeshLODResources& Source)
{
	for (const FStaticMeshSection& Section : Source.Sections)
	{
		FSection Descriptor;
		Descriptor.MaterialIndex = Section.MaterialIndex;
		Descriptor.FirstIndex = Section.FirstIndex;
		Descriptor.TriangleCount = Section.NumTriangles;
		Descriptor.Flags = (Section.bEnableCollision ? Collision : 0) | (Section.bCastShadow ? Shadow : 0) |
		                   (Section.bForceOpaque ? Opaque : 0) | (Section.bVisibleInRayTracing ? Visible : 0) |
		                   (Section.bAffectDistanceFieldLighting ? DistanceLighting : 0);
		if (!Descriptor.Serialize(Ar, Header, Lod))
		{
			return false;
		}
	}
	return true;
}

static bool GatherGeometry(FArchive& Ar, const FHeader& Header, const FStaticMeshLODResources& Source,
                           const FPerPlatformFloat& ScreenSize)
{
	// Reductions and lightmap UV generation may create geometry absent from the imported MeshDescription.
	// Decode the editor's resolved topology instead of shipping an editor vertex/index buffer or RHI data.
	const FStaticMeshVertexBuffers& Buffers = Source.VertexBuffers;
	const FStaticMeshVertexBuffer& Attributes = Buffers.StaticMeshVertexBuffer;
	const uint32 Count = Buffers.PositionVertexBuffer.GetNumVertices();
	const uint32 ColorsCount = Buffers.ColorVertexBuffer.GetNumVertices();
	if (Count > MaxVertices || Attributes.GetNumVertices() != Count || (ColorsCount > 0 && ColorsCount != Count) ||
	    Attributes.GetNumTexCoords() > MaxUvs)
	{
		return false;
	}
	FLod Lod;
	Lod.VertexCount = static_cast<int32>(Count);
	Lod.UvCount = static_cast<uint8>(Attributes.GetNumTexCoords());
	Lod.SectionCount = Source.Sections.Num();
	Lod.IndexCount = Source.IndexBuffer.GetNumIndices();
	Lod.MaxDeviation = Source.MaxDeviation;
	Lod.SourceBounds = Source.SourceMeshBounds;
	Lod.Layout = (Attributes.GetUseFullPrecisionUVs() ? FullUV : 0) |
	             (Attributes.GetUseHighPrecisionTangentBasis() ? HighTangents : 0) | (ColorsCount ? Colors : 0) |
	             (Source.bHasReversedIndices ? Reversed : 0) | (Source.bHasDepthOnlyIndices ? Depth : 0);
	for (int32 Target = 0; Target < UE_ARRAY_COUNT(Platforms); ++Target)
	{
		Lod.ScreenSizes[Target] = ScreenSize.GetValueForPlatform(FName(Platforms[Target]));
	}
	if (!Lod.Serialize(Ar) || !GatherSections(Ar, Header, Lod, Source))
	{
		return false;
	}
	for (uint32 Index = 0; Index < Count; ++Index)
	{
		FStaticMeshBuildVertex Vertex{};
		Vertex.Position = Buffers.PositionVertexBuffer.VertexPosition(Index);
		Vertex.TangentX = FVector3f(Attributes.VertexTangentX(Index));
		Vertex.TangentY = Attributes.VertexTangentY(Index);
		Vertex.TangentZ = FVector3f(Attributes.VertexTangentZ(Index));
		if (ColorsCount)
		{
			Vertex.Color = Buffers.ColorVertexBuffer.VertexColor(Index);
		}
		for (int32 Channel = 0; Channel < Lod.UvCount; ++Channel)
		{
			Vertex.UVs[Channel] = Attributes.GetVertexUV(Index, Channel);
		}
		if (!TransferVertex(Ar, Lod, Vertex))
		{
			return false;
		}
	}
	const FIndexArrayView Indices = Source.IndexBuffer.GetArrayView();
	if (Indices.Num() != Lod.IndexCount)
	{
		return false;
	}
	for (int32 Index = 0; Index < Indices.Num(); ++Index)
	{
		uint32 Vertex = Indices[Index];
		if (Vertex >= Count)
		{
			return false;
		}
		Ar << Vertex;
	}
	return !Ar.IsError();
}

static bool GatherResource(UStaticMesh& Mesh, ModContent::FResourceSlot& Slot, FString& Error)
{
	UStaticMesh* Pending[] = {&Mesh};
	FStaticMeshCompilingManager::Get().FinishCompilation(Pending);
	FinishMeshLighting(Mesh);
	FStaticMeshRenderData* Data = Mesh.GetRenderData();
	if (!Data || Mesh.SpeedTreeWind.IsValid() || (Data->RayTracingProxy && !Data->RayTracingProxy->bUsingRenderingLODs))
	{
		Error = TEXT("A static mesh needs resolved LODs, no SpeedTree wind and a shared geometry ray tracing proxy.");
		return false;
	}

	Slot.Kind = TEXT("StaticMesh");
	Slot.Version = Version;
	FMemoryWriter Ar(Slot.Input, true);
	FHeader Header;
	Header.Bounds = Data->Bounds;
	Header.MaterialCount = Mesh.GetStaticMaterials().Num();
	Header.LodCount = Data->LODResources.Num();
	Header.Flags = (Data->bLODsShareStaticLighting ? SharedLighting : 0) |
	               (Mesh.bSupportUniformlyDistributedSampling ? Sampling : 0) |
	               (Mesh.bSupportRayTracing ? EMeshFlags::RayTracing : 0) |
	               (Data->bHasNaniteFallbackMesh ? Fallback : 0);
	if (!GEngine || !GEngine->UseStaticMeshMinLODPerQualityLevels)
	{
		const FPerPlatformInt& Minimum = Mesh.GetMinLOD();
		Header.MobileBias = FMath::Clamp(
		    Minimum.GetValueForPlatform(TEXT("Mobile")) - Minimum.GetValueForPlatform(TEXT("Desktop")), 0, 255);
	}
	if (!Header.Serialize(Ar))
	{
		Error = TEXT("Invalid static mesh bounds, material table or LOD count.");
		return false;
	}
	for (int32 Index = 0; Index < Header.LodCount; ++Index)
	{
		if (!GatherGeometry(Ar, Header, Data->LODResources[Index], Data->ScreenSize[Index]))
		{
			Error = FString::Printf(TEXT("Cannot resolve static mesh geometry for LOD %d."), Index);
			return false;
		}
	}
	return GatherMeshNanite(Mesh, *Data, Ar, Error) && GatherMeshLighting(*Data, Ar, Error);
}

static void ExportReferences(UStaticMesh& Mesh, FArchive& Ar)
{
	Mesh.UObject::Serialize(Ar);
	Ar.UsingCustomVersion(FEditorObjectVersion::GUID);
	Ar.UsingCustomVersion(FFrameworkObjectVersion::GUID);
	Ar.UsingCustomVersion(FRenderingObjectVersion::GUID);
	Ar.UsingCustomVersion(FReleaseObjectVersion::GUID);
	Ar.UsingCustomVersion(FUE5MainStreamObjectVersion::GUID);
	Ar.UsingCustomVersion(FUE5ReleaseStreamObjectVersion::GUID);
	Ar.UsingCustomVersion(FFortniteMainBranchObjectVersion::GUID);

	// Exclude editor and cook-only fields on every target. Render data is inserted after the sockets.
	uint8 Strip = 5;
	uint8 ClassStrip = 0;
	bool bCooked = true;
	UObject* Body = Mesh.GetBodySetup();
	UObject* Navigation = Mesh.GetNavCollision();
	FGuid Lighting = Mesh.GetLightingGuid();
	Ar << Strip << ClassStrip << bCooked << Body << Navigation << Lighting << Mesh.Sockets;
}

static void ExportMaterials(UStaticMesh& Mesh, FArchive& Ar)
{
	bool bHasWind = false;
	int32 MaterialCount = Mesh.GetStaticMaterials().Num();
	Ar << bHasWind << MaterialCount;
	for (FStaticMaterial& Material : Mesh.GetStaticMaterials())
	{
		// FStaticMaterial's stream operator is private to the Engine binary on installed editor builds.
		Ar << Material.MaterialInterface << Material.MaterialSlotName << Material.UVChannelData;
		Ar << Material.OverlayMaterialInterface;
	}
}
} // namespace StaticMeshCompiler

bool CompileStaticMesh(UObject& Object, FArchive& Properties,
                       TFunctionRef<bool(ModContent::FResourceSlot&&)> AddResource, FString& Error)
{
	UStaticMesh* Mesh = Cast<UStaticMesh>(&Object);
	if (!Mesh || Mesh->GetClass() != UStaticMesh::StaticClass() || Mesh->IsTemplate())
	{
		Error = TEXT("The static mesh adapter requires a concrete UStaticMesh asset.");
		return false;
	}

	ModContent::FResourceSlot Slot;
	if (!StaticMeshCompiler::GatherResource(*Mesh, Slot, Error))
	{
		return false;
	}
	StaticMeshCompiler::ExportReferences(*Mesh, Properties);
	if (Properties.IsError() || !AddResource(MoveTemp(Slot)))
	{
		Error = TEXT("Cannot attach the static mesh resource to the portable export.");
		return false;
	}
	StaticMeshCompiler::ExportMaterials(*Mesh, Properties);
	if (Properties.IsError())
	{
		Error = TEXT("Invalid static mesh material references.");
		return false;
	}
	return true;
}
} // namespace Mod::Editor
