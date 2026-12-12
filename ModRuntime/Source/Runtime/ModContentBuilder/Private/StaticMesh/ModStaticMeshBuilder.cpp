// Copyright (c) 2026 Nelaric Contributors
/** @file ModStaticMeshBuilder.cpp
 * @brief Rebuilds static mesh render data from semantic attributes using
 * runtime buffer APIs.
 */
#include "ModStaticMeshBuilder.h"

#include "ModStaticMeshFormat.h"
#include "ModStaticMeshResources.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "StaticMeshResources.h"

namespace ModContent
{
namespace StaticMeshBuilder
{
using namespace StaticMeshIR;

/// Scalar attributes which are independent of the render buffer layout.
struct FGeometry
{
	/// Original topology in material section order.
	TArray<uint32> Indices;
	/// One complete vertex at each corner needed after normal/UV seam splitting.
	TArray<FStaticMeshBuildVertex> Vertices;
	/// Section ranges and validated vertex bounds.
	TArray<FStaticMeshSection> Sections;
};

static bool ReadGeometry(FArchive& Source, const FHeader& Header, const FLod& Lod, FGeometry& Geometry)
{
	// Validate a contiguous partition before visiting its ranges, bounding total work by the number of indices.
	uint32 First = 0;
	Geometry.Sections.Reserve(Lod.SectionCount);
	for (int32 Id = 0; Id < Lod.SectionCount; ++Id)
	{
		FSection Info;
		if (!Info.Serialize(Source, Header, Lod) || Info.FirstIndex != First)
		{
			return false;
		}
		FStaticMeshSection& Section = Geometry.Sections.AddDefaulted_GetRef();
		Section.MaterialIndex = Info.MaterialIndex;
		Section.FirstIndex = First;
		Section.NumTriangles = Info.TriangleCount;
		Section.MinVertexIndex = MAX_uint32;
		Section.bCastShadow = (Info.Flags & Shadow) != 0;
		Section.bEnableCollision = (Info.Flags & StaticMeshIR::Collision) != 0;
		Section.bForceOpaque = (Info.Flags & Opaque) != 0;
		Section.bVisibleInRayTracing = (Info.Flags & Visible) != 0;
		Section.bAffectDistanceFieldLighting = (Info.Flags & DistanceLighting) != 0;
		First += Info.TriangleCount * 3;
	}
	if (First != uint32(Lod.IndexCount))
	{
		return false;
	}
	Geometry.Vertices.SetNumZeroed(Lod.VertexCount);
	for (FStaticMeshBuildVertex& Vertex : Geometry.Vertices)
	{
		if (!TransferVertex(Source, Lod, Vertex))
		{
			return false;
		}
	}
	Geometry.Indices.Reserve(Lod.IndexCount);
	for (FStaticMeshSection& Section : Geometry.Sections)
	{
		for (uint32 Id = 0; Id < Section.NumTriangles * 3; ++Id)
		{
			uint32 Vertex = 0;
			Source << Vertex;
			if (Source.IsError() || Vertex >= uint32(Lod.VertexCount))
			{
				return false;
			}
			Geometry.Indices.Add(Vertex);
			Section.MinVertexIndex = FMath::Min(Section.MinVertexIndex, Vertex);
			Section.MaxVertexIndex = FMath::Max(Section.MaxVertexIndex, Vertex);
		}
	}
	return true;
}

static uint32 BuildVertices(FArchive& Ar, const FLod& Lod, const FGeometry& Geometry)
{
	// These resources are populated on the CPU. No command list, vertex factory or renderer is created here.
	FPositionVertexBuffer Positions;
	Positions.Init(Geometry.Vertices);
	Positions.Serialize(Ar, true);
	FStaticMeshVertexBuffer Attributes;
	Attributes.SetUseFullPrecisionUVs((Lod.Layout & FullUV) != 0);
	Attributes.SetUseHighPrecisionTangentBasis((Lod.Layout & HighTangents) != 0);
	Attributes.Init(Lod.VertexCount, Lod.UvCount);
	for (int32 Id = 0; Id < Lod.VertexCount; ++Id)
	{
		const FStaticMeshBuildVertex& V = Geometry.Vertices[Id];
		Attributes.SetVertexTangents(Id, V.TangentX, V.TangentY, V.TangentZ);
		for (int32 Channel = 0; Channel < Lod.UvCount; ++Channel)
		{
			Attributes.SetVertexUV(Id, Channel, V.UVs[Channel]);
		}
	}
	Attributes.Serialize(Ar, true);
	FColorVertexBuffer VertexColors;
	if (Lod.Layout & Colors)
	{
		VertexColors.Init(Geometry.Vertices);
	}
	VertexColors.Serialize(Ar, true);
	return Positions.GetNumVertices() * Positions.GetStride() + Attributes.GetResourceSize() +
	       VertexColors.GetNumVertices() * VertexColors.GetStride();
}

static uint32 WriteIndices(FArchive& Ar, const TArray<uint32>& Indices, EIndexBufferStride::Type Stride)
{
	FRawStaticIndexBuffer Buffer;
	Buffer.SetIndices(Indices, Stride);
	Buffer.Serialize(Ar, true);
	return Buffer.GetIndexDataSize();
}

static TArray<uint32> ReverseWinding(const TArray<uint32>& Indices)
{
	TArray<uint32> Result(Indices);
	for (int32 First = 0; First < Result.Num(); First += 3)
	{
		Swap(Result[First], Result[First + 2]);
	}
	return Result;
}

static TArray<uint32> BuildDepthIndices(const FGeometry& Geometry)
{
	// Position equality alone determines sharing in the depth-only pass, including vertices split at UV seams.
	TMap<FVector3f, uint32> Welded;
	TArray<uint32> Result;
	Result.Reserve(Geometry.Indices.Num());
	for (uint32 Index : Geometry.Indices)
	{
		Result.Add(Welded.FindOrAdd(Geometry.Vertices[Index].Position, Index));
	}
	return Result;
}

static double WriteDistribution(FArchive& Native, TArray<double>& Weights)
{
	// Build a Walker alias table. Double precision avoids overflow during rescaling of skewed triangle areas.
	double Total = 0;
	for (double Weight : Weights)
	{
		Total += Weight;
	}
	const int32 Count = Weights.Num();
	TArray<int32> Aliases, Under, Over;
	TArray<float> Probability;
	Aliases.Reserve(Count);
	Probability.Init(1.f, Count);
	for (int32 Id = 0; Id < Count; ++Id)
	{
		Aliases.Add(Id);
		Weights[Id] = Total == 0 ? 1.0 : Weights[Id] * Count / Total;
		(Weights[Id] < 1 ? Under : Over).Add(Id);
	}
	while (!Under.IsEmpty() && !Over.IsEmpty())
	{
		const int32 Low = Under.Pop(EAllowShrinking::No);
		const int32 High = Over.Pop(EAllowShrinking::No);
		Aliases[Low] = High;
		Probability[Low] = static_cast<float>(FMath::Clamp(Weights[Low], 0.0, 1.0));
		Weights[High] -= 1 - Weights[Low];
		(Weights[High] < 1 ? Under : Over).Add(High);
	}
	float TotalArea = static_cast<float>(Total);
	Native << Probability << Aliases << TotalArea;
	return Total;
}

static void BuildSamplers(FArchive& Native, const FGeometry& Geometry, bool bWeighted)
{
	TArray<double> SectionAreas, Triangles;
	for (const FStaticMeshSection& Section : Geometry.Sections)
	{
		Triangles.Reset();
		if (bWeighted)
		{
			const uint32* Index = Geometry.Indices.GetData() + Section.FirstIndex;
			for (uint32 Triangle = 0; Triangle < Section.NumTriangles; ++Triangle, Index += 3)
			{
				const FVector3d A(Geometry.Vertices[Index[0]].Position);
				const FVector3d B(Geometry.Vertices[Index[1]].Position);
				const FVector3d C(Geometry.Vertices[Index[2]].Position);
				Triangles.Add(((B - A) ^ (C - A)).Size() * 0.5);
			}
		}
		const double Area = WriteDistribution(Native, Triangles);
		if (bWeighted)
		{
			SectionAreas.Add(Area);
		}
	}
	WriteDistribution(Native, SectionAreas);
}

static void WriteLod(FArchive& Native, FLod& Lod, FGeometry& Geometry, const FHeader& Header,
                     const FModPlatformProfile& Profile)
{
	bool bHasGeometry = (Header.Flags & EMeshFlags::RayTracing) && Profile.bRayTracing;
	const bool bMirrored = (Lod.Layout & Reversed) != 0;
	const uint8 Omitted = (bHasGeometry ? 0 : 8) | (bMirrored ? 0 : 4);
	WriteStripFlags(Native, Omitted);
	bool bRemoved = false;
	bool bInline = true;
	Native << Geometry.Sections << Lod.SourceBounds << Lod.MaxDeviation << bRemoved << bInline << bHasGeometry;
	WriteStripFlags(Native, Omitted);
	uint32 BufferBytes = BuildVertices(Native, Lod, Geometry);
	// Avoid 16-bit device expansion issues on Android by selecting the wider format at specialization.
	const auto Stride =
	    Profile.Platform == TEXT("Android") ? EIndexBufferStride::Force32Bit : EIndexBufferStride::AutoDetect;
	BufferBytes += WriteIndices(Native, Geometry.Indices, Stride);
	uint32 ReversedBytes = bMirrored ? WriteIndices(Native, ReverseWinding(Geometry.Indices), Stride) : 0;
	TArray<uint32> DepthIndices;
	if (Lod.Layout & Depth)
	{
		DepthIndices = BuildDepthIndices(Geometry);
	}
	uint32 DepthBytes = WriteIndices(Native, DepthIndices, Stride);
	if (bMirrored)
	{
		ReversedBytes += WriteIndices(Native, ReverseWinding(DepthIndices), Stride);
	}
	if (bHasGeometry)
	{
		// A default offline header with zero data requests a normal runtime BLAS build from the geometry.
		FRayTracingGeometryOfflineDataHeader NoOfflineData;
		Native << NoOfflineData;
		TArray<uint8> Empty;
		Empty.BulkSerialize(Native);
	}
	BuildSamplers(Native, Geometry, (Header.Flags & Sampling) != 0);
	BufferBytes += DepthBytes + ReversedBytes;
	Native << BufferBytes << DepthBytes << ReversedBytes;
}

static void WriteRayTracing(FArchive& Native, bool bUseProxy, int32 Count)
{
	Native << bUseProxy;
	if (bUseProxy)
	{
		WriteStripFlags(Native);
		bool bUseRenderingLods = true;
		Native << bUseRenderingLods << Count;
		for (int32 Id = 0; Id < Count; ++Id)
		{
			// Rendering LODs own the buffers and the runtime geometry. The proxy binds them by matching index.
			bool bOwnBuffers = false;
			bool bOwnGeometry = false;
			bool bInlined = true;
			Native << bOwnBuffers << bOwnGeometry << bInlined;
		}
	}
}

static bool BuildRenderData(FArchive& Source, FArchive& Native, const FModPlatformProfile& Profile, FString& Error)
{
	FHeader Header;
	const FString Platform = Profile.Platform == TEXT("Win64") ? TEXT("Windows") : Profile.Platform;
	const int32 Target = MakeArrayView(Platforms).IndexOfByPredicate(
	    [&Platform](const TCHAR* Name) { return Platform.Equals(Name, ESearchCase::CaseSensitive); });
	if (!Header.Serialize(Source) || Target == INDEX_NONE)
	{
		Error = TEXT("Invalid static mesh header or unknown target platform.");
		return false;
	}
	if (Profile.bKeepMobileMinLOD)
	{
		Native << Header.MobileBias;
	}
	Native << Header.LodCount;
	float Sizes[MAX_STATIC_MESH_LODS]{};
	static_assert(MaxLods == MAX_STATIC_MESH_LODS);
	for (int32 Index = 0; Index < Header.LodCount; ++Index)
	{
		FLod Lod;
		FGeometry Geometry;
		if (!Lod.Serialize(Source) || !ReadGeometry(Source, Header, Lod, Geometry))
		{
			Error = FString::Printf(TEXT("Malformed static mesh geometry at LOD %d."), Index);
			return false;
		}
		Sizes[Index] = Lod.ScreenSizes[Target];
		WriteLod(Native, Lod, Geometry, Header, Profile);
	}
	uint8 InlineCount = static_cast<uint8>(Header.LodCount);
	Native << InlineCount;
	if (!BuildNanite(Source, Native, Profile, Error))
	{
		return false;
	}
	WriteRayTracing(Native, Profile.bRayTracing && (Header.Flags & EMeshFlags::RayTracing), Header.LodCount);
	if (!BuildLighting(Source, Native, Header.LodCount, Profile, Error))
	{
		return false;
	}
	uint8 Flags = (Header.Flags & SharedLighting ? 1 : 0) | (Header.Flags & Fallback ? 2 : 0);
	Native << Header.Bounds << Flags;
	bool bCooked = true;
	for (float& ScreenSize : Sizes)
	{
		Native << bCooked << ScreenSize;
	}
	WriteStripFlags(Native);
	return true;
}
} // namespace StaticMeshBuilder

bool BuildStaticMesh(const FResourceSlot& Slot, const FModPlatformProfile& Profile, FResourceArtifact& Out,
                     FString& Error)
{
	if (Slot.Kind != TEXT("StaticMesh") || Slot.Version != StaticMeshIR::Version || !Slot.Dependencies.IsEmpty() ||
	    Slot.Input.IsEmpty() || Slot.Input.Num() > StaticMeshIR::MaxBytes)
	{
		Error = TEXT("Invalid static mesh slot version, dependencies or length.");
		return false;
	}
	FMemoryReaderView Source(MakeArrayView(Slot.Input), true);
	FResourceArtifact Image;
	FMemoryWriter Native(Image.Bytes, true);
	Native.SetFilterEditorOnly(true);
	if (!StaticMeshBuilder::BuildRenderData(Source, Native, Profile, Error))
	{
		return false;
	}
	if (Source.IsError() || !Source.AtEnd() || Native.IsError() || Native.Tell() > MaxSectionSize)
	{
		Error = TEXT("Static mesh render data is truncated, ambiguous or oversized.");
		return false;
	}
	Out = MoveTemp(Image);
	return true;
}
} // namespace ModContent
