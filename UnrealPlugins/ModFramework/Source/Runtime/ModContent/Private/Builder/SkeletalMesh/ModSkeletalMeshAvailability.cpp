// Copyright (c) 2026 Nelaric Contributors
/** @file ModSkeletalMeshAvailability.cpp
 * @brief Emits UE 5.6 skeletal buffer descriptors without GPU access.
 * @details The installed engine exposes the built buffer properties but
 * does not export the LOD availability serializer.
 */
#include "ModSkeletalMeshAvailability.h"

#include "Rendering/SkeletalMeshLODRenderData.h"

namespace ModContent::SkinBuilder
{
namespace Availability
{
// The lookup buffer is populated only for variable influences. Its size
// cannot be inferred from the number of weights or the section maximum.
bool WriteSkin(FArchive& Native, const FSkinWeightVertexBuffer& Skin, uint32 Vertices)
{
	bool bVariable = Skin.GetVariableBonesPerVertex();
	uint32 MaxInfluences = Skin.GetMaxBoneInfluences();
	uint32 WeightCount = Skin.GetDataVertexBuffer()->GetNumBoneWeights();
	bool bWideBones = Skin.Use16BitBoneIndex();
	bool bWideWeights = Skin.Use16BitBoneWeight();
	uint32 LookupCount = Skin.GetLookupVertexBuffer()->GetNumVertices();
	if (Skin.GetNumVertices() != Vertices || LookupCount != (bVariable ? Vertices : 0u) || WeightCount < Vertices ||
	    WeightCount > uint64(Vertices) * MaxInfluences)
	{
		return false;
	}
	Native << bVariable << MaxInfluences << WeightCount << Vertices << bWideBones << bWideWeights << LookupCount;
	return !Native.IsError();
}

bool WriteVertices(FArchive& Native, const FStaticMeshVertexBuffers& Buffers)
{
	const auto& Attributes = Buffers.StaticMeshVertexBuffer;
	uint32 Vertices = Attributes.GetNumVertices();
	uint32 Channels = Attributes.GetNumTexCoords();
	bool bFullUV = Attributes.GetUseFullPrecisionUVs();
	bool bPrecise = Attributes.GetUseHighPrecisionTangentBasis();
	uint32 PositionStride = Buffers.PositionVertexBuffer.GetStride();
	uint32 ColorCount = Buffers.ColorVertexBuffer.GetNumVertices();
	uint32 ColorStride = Buffers.ColorVertexBuffer.GetStride();
	if (!Vertices || Vertices != Buffers.PositionVertexBuffer.GetNumVertices() ||
	    (ColorCount && ColorCount != Vertices))
	{
		return false;
	}
	Native << Channels << Vertices << bFullUV << bPrecise;
	Native << PositionStride << Vertices << ColorStride << ColorCount;
	return !Native.IsError();
}
} // namespace Availability

bool WriteAvailability(FArchive& Native, FSkeletalMeshLODRenderData& Render)
{
	auto& Indices = Render.MultiSizeIndexContainer;
	if (!Indices.IsIndexBufferValid())
	{
		return false;
	}
	uint8 Width = Indices.GetDataTypeSize();
	Native << Width;
	Indices.GetIndexBuffer()->SerializeMetaData(Native);
	if (!Availability::WriteVertices(Native, Render.StaticVertexBuffers) ||
	    !Availability::WriteSkin(Native, Render.SkinWeightVertexBuffer, Render.GetNumVertices()))
	{
		return false;
	}
	if (Render.HasClothData())
	{
		const auto& Cloth = Render.ClothVertexBuffer;
		TArray<FClothBufferIndexMapping> Mapping(Cloth.GetClothIndexMapping());
		uint32 Stride = Cloth.GetStride();
		uint32 Count = Cloth.GetNumVertices();
		Native << Mapping << Stride << Count;
	}
	Render.SkinWeightProfilesData.SerializeMetaData(Native);
	Native << Render.SourceRayTracingGeometry.RawDataHeader;
	return !Native.IsError();
}
} // namespace ModContent::SkinBuilder
