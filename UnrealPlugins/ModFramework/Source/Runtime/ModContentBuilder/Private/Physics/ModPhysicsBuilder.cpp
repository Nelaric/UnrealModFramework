// Copyright (c) 2026 Nelaric Contributors
/** @file ModPhysicsBuilder.cpp
 * @brief Builds Chaos hulls, welded triangle meshes and navigation surfaces
 * in the running game's format.
 */
#include "ModPhysicsBuilder.h"

#include "Chaos/ChaosArchive.h"
#include "Chaos/Convex.h"
#include "Chaos/TriangleMeshImplicitObject.h"
#include "HAL/PlatformProperties.h"
#include "Physics/ModPhysicsFormat.h"
#include "PhysicsEngine/BodySetup.h"
#include "Serialization/BulkData.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

namespace ModContent
{
namespace
{
using FChaosMesh = Chaos::FTriangleMeshImplicitObject;
using FHullPoint = Chaos::FConvex::FVec3Type;

// Reject input that loses its third dimension when narrowed for Chaos. Building a native
// hull from coincident, collinear or coplanar points can leave its mass properties undefined.
bool HasVolume(const TArray<FHullPoint>& Points)
{
	const FVector Origin(Points[0]);
	FVector Axis = FVector::ZeroVector;
	for (const FHullPoint& Point : Points)
	{
		const FVector Offset = FVector(Point) - Origin;
		if (Offset.SizeSquared() > Axis.SizeSquared())
		{
			Axis = Offset;
		}
	}
	FVector Normal = FVector::ZeroVector;
	for (const FHullPoint& Point : Points)
	{
		const FVector Candidate = FVector::CrossProduct(Axis, FVector(Point) - Origin);
		if (Candidate.SizeSquared() > Normal.SizeSquared())
		{
			Normal = Candidate;
		}
	}
	if (!Normal.Normalize())
	{
		return false;
	}
	const double Tolerance = FMath::Max(1.e-4, Axis.Size() * 1.e-6);
	for (const FHullPoint& Point : Points)
	{
		if (FMath::Abs(FVector::DotProduct(Normal, FVector(Point) - Origin)) > Tolerance)
		{
			return true;
		}
	}
	return false;
}

bool BuildHulls(const Collision::FBody& Body, TArray<Chaos::FImplicitObjectPtr>& Hulls)
{
	for (const TArray<FVector>& Source : Body.Hulls)
	{
		TArray<FHullPoint> Points;
		Points.Reserve(Source.Num());
		for (const FVector& Vertex : Source)
		{
			Points.Emplace(float(Vertex.X), float(Vertex.Y), float(Vertex.Z));
		}
		if (!HasVolume(Points))
		{
			return false;
		}
		// Body setups are shared between instances. The instance supplies the collision margin.
		Chaos::FConvexPtr Hull(new Chaos::FConvex(Points, 0));
		if (!Hull->IsValidGeometry() || !FMath::IsFinite(Hull->GetVolume()) || Hull->GetVolume() <= 0)
		{
			return false;
		}
		Hulls.Emplace(Hull.GetReference());
	}
	return true;
}

// Sorting bounds the work even when untrusted input was chosen to produce hash collisions.
// Retain source indices so skinned meshes can update the welded particle buffers.
void WeldPositions(const TArray<FVector3f>& Source, TArray<FVector3f>& Welded, TArray<int32>& VertexMap)
{
	TArray<int32> Order;
	Order.Reserve(Source.Num());
	for (int32 Index = 0; Index < Source.Num(); ++Index)
	{
		Order.Add(Index);
	}
	Order.Sort(
	    [&Source](int32 A, int32 B)
	    {
		    const FVector3f& X = Source[A];
		    const FVector3f& Y = Source[B];
		    if (X.X != Y.X)
		    {
			    return X.X < Y.X;
		    }
		    return X.Y != Y.Y ? X.Y < Y.Y : X.Z < Y.Z;
	    });

	VertexMap.SetNumUninitialized(Source.Num());
	for (int32 Index : Order)
	{
		if (Welded.IsEmpty() || Welded.Last() != Source[Index])
		{
			Welded.Add(Source[Index]);
		}
		VertexMap[Index] = Welded.Num() - 1;
	}
}

template <typename IndexType>
Chaos::FTriangleMeshImplicitObjectPtr BuildMesh(const Collision::FBody& Body, const TArray<FVector3f>& Welded,
                                                TUniquePtr<TArray<int32>> VertexMap, TArray<int32>& FaceRemap)
{
	TArray<Chaos::TVec3<IndexType>> Faces;
	TArray<uint16> Materials;
	auto SourceFaces = MakeUnique<TArray<int32>>();
	for (int32 Offset = 0; Offset < Body.Indices.Num(); Offset += 3)
	{
		const int32 A = (*VertexMap)[Body.Indices[Offset]];
		const int32 B = (*VertexMap)[Body.Indices[Offset + 1]];
		const int32 C = (*VertexMap)[Body.Indices[Offset + 2]];
		// Welding can collapse a triangle. Exclude it from collision but preserve source face numbering.
		const FVector3f Normal = FVector3f::CrossProduct(Welded[B] - Welded[A], Welded[C] - Welded[A]);
		if (Normal.SizeSquared() <= UE_SMALL_NUMBER)
		{
			continue;
		}
		Faces.Emplace(IndexType(Body.bFlip ? B : A), IndexType(Body.bFlip ? A : B), IndexType(C));
		SourceFaces->Add(Offset / 3);
		if (!Body.Materials.IsEmpty())
		{
			Materials.Add(Body.Materials[Offset / 3]);
		}
	}
	if (Faces.IsEmpty())
	{
		return nullptr;
	}
	FChaosMesh::ParticlesType Particles;
	Particles.AddParticles(Welded.Num());
	for (int32 Index = 0; Index < Welded.Num(); ++Index)
	{
		Particles.SetX(Index, Welded[Index]);
	}
	const int32 FaceCount = Faces.Num();
	Chaos::FTriangleMeshImplicitObjectPtr Mesh(new FChaosMesh(MoveTemp(Particles), MoveTemp(Faces), MoveTemp(Materials),
	                                                          MoveTemp(SourceFaces), MoveTemp(VertexMap)));
	if (Body.bFaceRemap)
	{
		// The native BVH builder may permute faces. The body needs its post-build mapping.
		FaceRemap.Reserve(FaceCount);
		for (int32 Face = 0; Face < FaceCount; ++Face)
		{
			FaceRemap.Add(Mesh->GetExternalFaceIndexFromInternal(Face));
		}
	}
	return Mesh;
}

bool BuildBody(Collision::FBody& Body, TArray<uint8>& Bytes)
{
	TArray<Chaos::FImplicitObjectPtr> Hulls;
	if (!BuildHulls(Body, Hulls))
	{
		return false;
	}
	TArray<Chaos::FTriangleMeshImplicitObjectPtr> Meshes;
	TArray<int32> FaceRemap;
	if (!Body.Positions.IsEmpty())
	{
		TArray<FVector3f> Welded;
		auto VertexMap = MakeUnique<TArray<int32>>();
		WeldPositions(Body.Positions, Welded, *VertexMap);
		auto Mesh = Welded.Num() < MAX_uint16 ? BuildMesh<uint16>(Body, Welded, MoveTemp(VertexMap), FaceRemap)
		                                      : BuildMesh<int32>(Body, Welded, MoveTemp(VertexMap), FaceRemap);
		if (!Mesh)
		{
			return false;
		}
		Meshes.Add(MoveTemp(Mesh));
	}
	FBodySetupUVInfo HitInfo;
	if (Body.bHitUV)
	{
		HitInfo.IndexBuffer = MoveTemp(Body.Indices);
		HitInfo.VertUVs = MoveTemp(Body.UVs);
		HitInfo.VertPositions.Reserve(Body.Positions.Num());
		for (const FVector3f& Vertex : Body.Positions)
		{
			HitInfo.VertPositions.Emplace(Vertex);
		}
	}
	FMemoryWriter Writer(Bytes);
	Chaos::FChaosArchive Payload(Writer);
	// FChaosDerivedDataReader<float, 3> reads an explicit precision marker before the object arrays.
	int32 Precision = sizeof(float);
	Payload << Precision;
	Payload << Hulls;
	Payload << Meshes;
	Payload << HitInfo;
	Payload << FaceRemap;
	return !Writer.IsError();
}

bool BuildNavigation(Collision::FNavigation& Geometry, TArray<uint8>& Bytes)
{
	FBox Bounds(ForceInitToZero);
	for (const FVector& Point : Geometry.Vertices)
	{
		Bounds += Point;
	}
	for (const FVector& Point : Geometry.ConvexVertices)
	{
		Bounds += Point;
	}
	FMemoryWriter Writer(Bytes);
	uint8 LittleEndian = PLATFORM_LITTLE_ENDIAN;
	Writer << LittleEndian << Geometry.Vertices << Geometry.Triangles << Geometry.ConvexVertices
	       << Geometry.ConvexTriangles << Geometry.ShapeStarts << Bounds;
	return !Writer.IsError();
}

bool WriteFormat(const FString& Format, TArray<uint8>& Bulk, FResourceArtifact& Out, bool bBody)
{
	FResourceArtifact Artifact;
	FMemoryWriter Writer(Artifact.Bytes);
	bool bHasPayload = !Bulk.IsEmpty();
	if (bBody)
	{
		Writer << bHasPayload;
	}
	int32 Count = bHasPayload ? 1 : 0;
	Writer << Count;
	if (!bHasPayload)
	{
		Out = MoveTemp(Artifact);
		return true;
	}
	Artifact.Names.Add(Format);
	Artifact.Relocations.Add({int32(Writer.Tell()), ERelocation::Name, 0, 0});
	uint64 NamePlaceholder = 0;
	Writer << NamePlaceholder;
	// Inline payloads in both native readers rebase the offset to the current stream position.
	// The short metadata record represents byte count and on-disk length as separate int32 fields.
	uint32 Flags = BULKDATA_ForceInlinePayload;
	int32 Size = Bulk.Num();
	int64 Offset = 0;
	Writer << Flags << Size << Size << Offset;
	Writer.Serialize(Bulk.GetData(), Size);
	if (Writer.IsError())
	{
		return false;
	}
	Out = MoveTemp(Artifact);
	return true;
}
} // namespace

bool BuildPhysics(const FResourceSlot& Slot, const FModPlatformProfile& Profile, FResourceArtifact& Out, FString& Error)
{
	const FString Format = ANSI_TO_TCHAR(FPlatformProperties::GetPhysicsFormat());
	if (!Slot.Kind.Equals(TEXT("Physics"), ESearchCase::CaseSensitive) || Slot.Version != 1 ||
	    !Slot.Dependencies.IsEmpty() || Slot.Input.IsEmpty() || Slot.Input.Num() > Collision::MaxGeometryBytes ||
	    Profile.Architecture.IsEmpty() || Format != TEXT("Chaos"))
	{
		Error = TEXT("Incompatible collision format or resource envelope.");
		return false;
	}

	FMemoryReader Reader(Slot.Input);
	Collision::EShape Kind = Collision::EShape::Body;
	Reader << Kind;
	TArray<uint8> Bulk;
	if (Kind == Collision::EShape::Body)
	{
		Collision::FBody Body;
		if (!Collision::TransferBody(Reader, Body) || Reader.Tell() != Reader.TotalSize())
		{
			Error = TEXT("Invalid portable body setup geometry.");
			return false;
		}
		const uint8 Mode = Body.TraceMode == CTF_UseDefault ? Profile.DefaultShapeComplexity : Body.TraceMode;
		if (Mode <= CTF_UseDefault || Mode >= CTF_MAX)
		{
			Error = TEXT("The game has no valid default shape complexity.");
			return false;
		}
		if (Mode == CTF_UseComplexAsSimple)
		{
			Body.Hulls.Reset();
		}
		else if (Mode == CTF_UseSimpleAsComplex)
		{
			Body.Positions.Reset();
			Body.Indices.Reset();
			Body.Materials.Reset();
			Body.UVs.Reset();
		}
		Body.bHitUV = !Body.Indices.IsEmpty() && (Body.bHitUV || Profile.bSupportUVFromHitResults);
		const bool bHasShapes = !Body.Hulls.IsEmpty() || !Body.Indices.IsEmpty();
		if ((bHasShapes && !BuildBody(Body, Bulk)) || !WriteFormat(Format, Bulk, Out, true))
		{
			Error = TEXT("Invalid Chaos body setup, degenerate collision or failed geometry build.");
			return false;
		}
		return true;
	}
	if (Kind == Collision::EShape::Navigation)
	{
		Collision::FNavigation Geometry;
		if (!Collision::TransferNavigation(Reader, Geometry) || Reader.Tell() != Reader.TotalSize() ||
		    !BuildNavigation(Geometry, Bulk) || !WriteFormat(TEXT("NavCollision_Chaos"), Bulk, Out, false))
		{
			Error = TEXT("Invalid navigation collision or failed navigation geometry build.");
			return false;
		}
		return true;
	}
	Error = TEXT("Unknown collision geometry schema.");
	return false;
}
} // namespace ModContent
