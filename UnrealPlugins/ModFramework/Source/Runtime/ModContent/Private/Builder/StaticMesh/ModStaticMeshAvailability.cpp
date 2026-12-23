// Copyright (c) 2026 Nelaric Contributors
/** @file ModStaticMeshAvailability.cpp
 * @brief Writes the resident description of an external static mesh LOD.
 * @details UE uses these counts to allocate streaming buffers before the
 * first bulk read. The buffer metadata serializers are private to Engine.
 */
#include "ModStaticMeshAvailability.h"

#include "RHIResources.h"

namespace ModContent::StaticMeshBuilder
{
namespace Availability
{
/// UE 5.6 reserves the low bit for a retired adjacency buffer.
enum EFlags : uint32
{
	HasDepth = 1u << 1,
	HasReversed = 1u << 2,
	HasReversedDepth = 1u << 3,
	HasColors = 1u << 4
};

// Additional buffers are allocated when the stream arrives. Their
// presence is known from the flags, but no index count is cached yet.
void WriteIndex(FArchive& Native, int32 Count, uint32 Bytes)
{
	bool bWide = Count > 0 && Bytes == uint32(Count) * sizeof(uint32);
	Native << Count << bWide;
}
} // namespace Availability

void WriteAvailability(FArchive& Native, const StaticMeshIR::FLod& Lod, uint32 IndexBytes, uint32 DepthBytes)
{
	const uint32 Count = static_cast<uint32>(Lod.IndexCount);
	const bool bDepth = (Lod.Layout & StaticMeshIR::Depth) != 0;
	const bool bReversed = (Lod.Layout & StaticMeshIR::Reversed) != 0;
	const bool bColor = (Lod.Layout & StaticMeshIR::Colors) != 0;
	if ((IndexBytes != 2 * Count && IndexBytes != 4 * Count) ||
	    (bDepth ? DepthBytes != 2 * Count && DepthBytes != 4 * Count : DepthBytes != 0))
	{
		Native.SetError();
		return;
	}

	uint32 Flags = (bDepth ? Availability::HasDepth : 0u) | (bReversed ? Availability::HasReversed : 0u) |
	               (bDepth && bReversed ? Availability::HasReversedDepth : 0u) |
	               (bColor ? Availability::HasColors : 0u);
	uint32 DepthTriangles = bDepth ? Count / 3 : 0;
	Native << DepthTriangles << Flags;

	uint32 TexCoords = Lod.UvCount;
	uint32 Vertices = static_cast<uint32>(Lod.VertexCount);
	bool bFullUV = (Lod.Layout & StaticMeshIR::FullUV) != 0;
	bool bHighTangents = (Lod.Layout & StaticMeshIR::HighTangents) != 0;
	uint32 PositionStride = sizeof(FVector3f);
	uint32 ColorStride = bColor ? sizeof(FColor) : 0;
	uint32 ColorCount = bColor ? Vertices : 0;
	Native << TexCoords << Vertices << bFullUV << bHighTangents;
	Native << PositionStride << Vertices << ColorStride << ColorCount;

	// Main, reversed, depth-only, reversed depth-only and wireframe.
	Availability::WriteIndex(Native, Lod.IndexCount, IndexBytes);
	Availability::WriteIndex(Native, INDEX_NONE, 0);
	Availability::WriteIndex(Native, bDepth ? Lod.IndexCount : 0, DepthBytes);
	Availability::WriteIndex(Native, INDEX_NONE, 0);
	Availability::WriteIndex(Native, INDEX_NONE, 0);
	FRayTracingGeometryOfflineDataHeader Offline;
	Native << Offline;
}
} // namespace ModContent::StaticMeshBuilder
