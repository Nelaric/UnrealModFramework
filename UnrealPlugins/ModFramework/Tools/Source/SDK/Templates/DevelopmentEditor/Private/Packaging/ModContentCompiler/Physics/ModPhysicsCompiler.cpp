// Copyright (c) 2026 Nelaric Contributors
/** @file ModPhysicsCompiler.cpp
 * @brief Preserves body and navigation geometry while deferring Chaos and
 * inline bulk generation.
 */
#include "ModPhysicsCompiler.h"

#include "Engine/StaticMesh.h"
#include "Interfaces/Interface_CollisionDataProvider.h"
#include "NavAreas/NavArea.h"
#include "NavCollision.h"
#include "Physics/ModPhysicsFormat.h"
#include "PhysicsEngine/BodySetup.h"
#include "PhysicsEngine/SkeletalBodySetup.h"
#include "Serialization/MemoryWriter.h"
#include "StaticMeshResources.h"
#include "UObject/ExternalPhysicsCustomObjectVersion.h"
#include "UObject/FortniteMainBranchObjectVersion.h"
#include "UObject/FortniteReleaseBranchCustomObjectVersion.h"

namespace Mod::Editor
{
namespace
{
using namespace ModContent::Collision;

// GetCookInfo resolves CTF_UseDefault and suppresses data using the author project's preferences.
// A portable body must instead preserve the candidate hulls and triangle streams until L2.
bool GatherHulls(const UBodySetup& Setup, FBody& Geometry)
{
	if (Geometry.TraceMode == CTF_UseComplexAsSimple ||
	    (!Setup.bGenerateNonMirroredCollision && !Setup.bGenerateMirroredCollision))
	{
		return true;
	}
	int32 Budget = 65536;
	for (const auto& Element : Setup.AggGeom.ConvexElems)
	{
		const FTransform Transform = Element.GetTransform();
		if (!Transform.IsValid() || Element.VertexData.Num() < 4 ||
		    Element.VertexData.Num() > FMath::Min(4096, Budget) || Geometry.Hulls.Num() >= 2048)
		{
			return false;
		}
		Budget -= Element.VertexData.Num();
		TArray<FVector>& Points = Geometry.Hulls.AddDefaulted_GetRef();
		Points.Reserve(Element.VertexData.Num());
		for (const FVector& Vertex : Element.VertexData)
		{
			Points.Add(Transform.TransformPosition(Vertex));
		}
	}
	if (Setup.bGenerateMirroredCollision && Setup.bGenerateNonMirroredCollision)
	{
		// Chaos constructs both instances from ordinary body-space coordinates.
		const int32 Original = Geometry.Hulls.Num();
		Geometry.Hulls.Reserve(Original * 2);
		for (int32 Index = 0; Index < Original; ++Index)
		{
			Geometry.Hulls.Emplace(Geometry.Hulls[Index]);
		}
	}
	return true;
}

bool GatherStaticTriangles(UStaticMesh& Mesh, bool bAll, FBody& Geometry)
{
	// The public provider omits UVs when the editor does not use hit queries. Resolve the same
	// section and vertex order directly, including the separate complex collision mesh.
	UStaticMesh& Asset = Mesh.ComplexCollisionMesh ? *Mesh.ComplexCollisionMesh.Get() : Mesh;
	const FStaticMeshRenderData* Data = Asset.GetRenderData();
	if (!Data || Data->LODResources.Num() == 0)
	{
		return false;
	}
	const int32 Index = bAll ? 0 : FMath::Clamp(Asset.LODForCollision, 0, Data->LODResources.Num() - 1);
	const auto& Lod = Data->LODResources[Index];
	const auto& Positions = Lod.VertexBuffers.PositionVertexBuffer;
	const auto& Attributes = Lod.VertexBuffers.StaticMeshVertexBuffer;
	if (Attributes.GetNumVertices() != Positions.GetNumVertices() || Attributes.GetNumTexCoords() > 8 ||
	    !Lod.IndexBuffer.GetAllowCPUAccess())
	{
		return false;
	}
	const FIndexArrayView Indices = Lod.IndexBuffer.GetArrayView();
	TMap<uint32, int32> Reindex;
	Geometry.bFlip = true;
	for (int32 Id = 0; Id < Lod.Sections.Num(); ++Id)
	{
		if (!bAll && !Asset.GetSectionInfoMap().Get(Index, Id).bEnableCollision)
		{
			continue;
		}
		const FStaticMeshSection& Section = Lod.Sections[Id];
		const int64 End = Section.FirstIndex + 3LL * Section.NumTriangles;
		if (End > Indices.Num() || Section.NumTriangles > uint32(MaxTriangles - Geometry.Materials.Num()) ||
		    Section.MaterialIndex < 0 || Section.MaterialIndex > MAX_uint16)
		{
			return false;
		}
		for (int32 Corner = static_cast<int32>(Section.FirstIndex); Corner < End; ++Corner)
		{
			const uint32 Vertex = Indices[Corner];
			if (Vertex >= Positions.GetNumVertices())
			{
				return false;
			}
			int32& Mapped = Reindex.FindOrAdd(Vertex, INDEX_NONE);
			if (Mapped == INDEX_NONE)
			{
				if (Geometry.Positions.Num() >= MaxVertices)
				{
					return false;
				}
				Mapped = Geometry.Positions.Add(Positions.VertexPosition(Vertex));
				if (!Mapped)
				{
					Geometry.UVs.SetNum(Attributes.GetNumTexCoords());
				}
				for (int32 Channel = 0; Channel < Geometry.UVs.Num(); ++Channel)
				{
					Geometry.UVs[Channel].Emplace(Attributes.GetVertexUV(Vertex, Channel));
				}
			}
			Geometry.Indices.Add(Mapped);
		}
		for (uint32 Face = 0; Face < Section.NumTriangles; ++Face)
		{
			Geometry.Materials.Add(static_cast<uint16>(Section.MaterialIndex));
		}
	}
	return true;
}

bool GatherTriangles(const UBodySetup& Setup, FBody& Geometry)
{
	if (Geometry.TraceMode == CTF_UseSimpleAsComplex)
	{
		return true;
	}
	if (UStaticMesh* Asset = Cast<UStaticMesh>(Setup.GetOuter()))
	{
		return GatherStaticTriangles(*Asset, Setup.bMeshCollideAll, Geometry);
	}
	auto* Provider = Cast<IInterface_CollisionDataProvider>(Setup.GetOuter());
	if (!Provider || !Provider->ContainsPhysicsTriMeshData(Setup.bMeshCollideAll))
	{
		return true;
	}
	FTriMeshCollisionData Mesh;
	if (!Provider->GetPhysicsTriMeshData(&Mesh, Setup.bMeshCollideAll) || Mesh.Indices.IsEmpty() ||
	    Mesh.Indices.Num() > MaxTriangles || Mesh.Vertices.Num() > MaxVertices)
	{
		return false;
	}
	Geometry.bFlip = Mesh.bFlipNormals;
	Geometry.Positions = MoveTemp(Mesh.Vertices);
	Geometry.Materials = MoveTemp(Mesh.MaterialIndices);
	Geometry.Indices.Reserve(3 * Mesh.Indices.Num());
	for (const FTriIndices& Face : Mesh.Indices)
	{
		Geometry.Indices.Append({Face.v0, Face.v1, Face.v2});
	}
	Geometry.UVs = MoveTemp(Mesh.UVs);
	return true;
}

bool CollectBody(UBodySetup& Setup, FBody& Geometry, FString& Error)
{
	if (Setup.IsTemplate() || Setup.bNeverNeedsCookedCollisionData)
	{
		return true;
	}
	Geometry.TraceMode = static_cast<uint8>(Setup.CollisionTraceFlag.GetValue());
	Geometry.bHitUV = Setup.bSupportUVsAndFaceRemap;
	Geometry.bFaceRemap = Setup.bSupportUVsAndFaceRemap;
	if (Geometry.TraceMode >= CTF_MAX || !GatherHulls(Setup, Geometry) || !GatherTriangles(Setup, Geometry))
	{
		Error = TEXT("The body setup has invalid or missing source collision geometry.");
		return false;
	}
	return true;
}

bool WriteBody(UBodySetup& Setup, FArchive& Properties, TFunctionRef<bool(ModContent::FResourceSlot&&)> AddResource,
               FString& Error)
{
	FBody Geometry;
	if (!CollectBody(Setup, Geometry, Error))
	{
		return false;
	}
	Setup.UObject::Serialize(Properties);
	Properties.UsingCustomVersion(FExternalPhysicsCustomObjectVersion::GUID);
	Properties.UsingCustomVersion(FFortniteMainBranchObjectVersion::GUID);
	Properties.UsingCustomVersion(FFortniteReleaseBranchCustomObjectVersion::GUID);
	bool bCooked = true;
	bool bHasPayload = !Geometry.Hulls.IsEmpty() || !Geometry.Indices.IsEmpty();
	Properties << Setup.BodySetupGuid << bCooked;
	if (!bHasPayload)
	{
		// Sphere, capsule and box geometry is completely represented in the reflected aggregate.
		int32 NumFormats = 0;
		Properties << bHasPayload << NumFormats;
		return !Properties.IsError();
	}

	ModContent::FResourceSlot Slot;
	Slot.Kind = TEXT("Physics");
	FMemoryWriter Writer(Slot.Input);
	EShape Kind = EShape::Body;
	Writer << Kind;
	if (!TransferBody(Writer, Geometry))
	{
		Error =
		    TEXT("Body setup geometry exceeds the size limit or contains invalid hull, index, material or UV data.");
		return false;
	}
	return !Properties.IsError() && AddResource(MoveTemp(Slot));
}

bool WriteNavigation(UNavCollision& Nav, FArchive& Properties,
                     TFunctionRef<bool(ModContent::FResourceSlot&&)> AddResource, FString& Error)
{
	Nav.UObject::Serialize(Properties);
	// The engine's version-four protocol retains a reserved GUID before the cooked marker.
	uint32 Tag = 0xA237F237;
	int32 Version = 4;
	FGuid Reserved;
	bool bCooked = true;
	Properties << Tag << Version << Reserved << bCooked;

	if (Nav.bGatherConvexGeometry || !Nav.BoxCollision.IsEmpty() || !Nav.CylinderCollision.IsEmpty())
	{
		if (Nav.IsTemplate())
		{
			int32 NumFormats = 0;
			Properties << NumFormats;
		}
		else
		{
			Nav.GatherCollision();
			FNavigation Geometry;
			Geometry.Vertices.Append(Nav.GetTriMeshCollision().VertexBuffer);
			Geometry.Triangles.Append(Nav.GetTriMeshCollision().IndexBuffer);
			Geometry.ConvexVertices.Append(Nav.GetConvexCollision().VertexBuffer);
			Geometry.ConvexTriangles.Append(Nav.GetConvexCollision().IndexBuffer);
			Geometry.ShapeStarts.Append(Nav.ConvexShapeIndices);

			ModContent::FResourceSlot Slot;
			Slot.Kind = TEXT("Physics");
			FMemoryWriter Writer(Slot.Input);
			EShape Kind = EShape::Navigation;
			Writer << Kind;
			if (!TransferNavigation(Writer, Geometry))
			{
				Error = TEXT("Invalid or oversized navigation collision geometry.");
				return false;
			}
			if (Properties.IsError() || !AddResource(MoveTemp(Slot)))
			{
				return false;
			}
		}
	}
	Properties << Nav.AreaClass;
	return !Properties.IsError();
}
} // namespace

bool CompilePhysics(UObject& Object, FArchive& Properties, TFunctionRef<bool(ModContent::FResourceSlot&&)> AddResource,
                    FString& Error)
{
	// Only classes whose entire native tail is known can bypass their virtual serializer.
	UClass* Type = Object.GetClass();
	if (Type == UBodySetup::StaticClass() || Type == USkeletalBodySetup::StaticClass())
	{
		return WriteBody(static_cast<UBodySetup&>(Object), Properties, AddResource, Error);
	}
	if (Type == UNavCollision::StaticClass())
	{
		return WriteNavigation(static_cast<UNavCollision&>(Object), Properties, AddResource, Error);
	}
	Error = TEXT("Unsupported collision serializer for ") + Type->GetPathName();
	return false;
}
} // namespace Mod::Editor
