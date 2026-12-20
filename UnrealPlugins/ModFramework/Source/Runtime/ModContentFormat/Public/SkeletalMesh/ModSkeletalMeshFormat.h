// Copyright (c) 2026 Nelaric Contributors
/** @file ModSkeletalMeshFormat.h
 * @brief Target-independent skeletal mesh descriptors.
 * @details Vertex streams retain vectors and source weights. The game
 * selects index width, buffer layout and morph compression.
 */
#pragma once

#include "CoreMinimal.h"

namespace ModContent
{
struct FPortablePackage;
struct FPortableExport;
} // namespace ModContent

/// Field-wise records shared between editing and runtime.
namespace ModContent::SkeletalMeshIR
{
/** @brief Propagates LOD material overrides to new draw sections.
 * @param Package Validated package supplying the property name table.
 * @param[in,out] Object Materialization copy of the skeletal mesh export.
 * @param Sections Source section indices per output LOD, empty for identity.
 * @return True when all affected tagged arrays and offsets were updated.
 * @pre Each new section maps to one source section in original draw order.
 * @post Discard the materialization copy on failure.
 */
MODCONTENTFORMAT_API bool RemapMaterials(const FPortablePackage& Package, FPortableExport& Object,
                                         TConstArrayView<TArray<int32>> Sections);

/// Resident geometry without a streaming descriptor.
inline constexpr uint32 Version = 1;
/// Geometry with per-platform limits between the header and bone parents.
inline constexpr uint32 StreamableVersion = 2;
/// Resident geometry with per-LOD bone influence settings.
inline constexpr uint32 InfluenceVersion = 3;
/// Streamable geometry with per-LOD bone influence settings.
inline constexpr uint32 StreamableInfluenceVersion = 4;
/// Maximum number of nonzero bone weights per vertex.
inline constexpr int32 MaxVertexInfluences = 12;

/** @brief Checks for the optional streaming descriptor.
 * @param Revision Skeletal mesh slot revision.
 * @return True if the streaming limits follow the header.
 */
inline constexpr bool HasStreaming(uint32 Revision)
{
	return Revision == StreamableVersion || Revision == StreamableInfluenceVersion;
}

/// Inherit the host game's skeletal mesh LOD streaming policy.
inline constexpr uint8 HostDefault = 255;
/// Input and output limits for a single mesh, in bytes.
inline constexpr int32 MaxBytes = 256 * 1024 * 1024;
/// Total number of vertices admitted per LOD, before any buffer allocations.
inline constexpr int32 MaxVertices = 1024 * 1024;
/// Limit for the triangle list of one LOD.
inline constexpr int32 MaxIndices = 6 * 1024 * 1024;
/// Upper bound on the number of independently encoded material sections.
inline constexpr int32 MaxSections = 8192;
/// Upper bound on imported levels of detail.
inline constexpr int32 MaxLods = 8;
/// Wire order for vertex attribute masks and LOD streaming limits.
inline constexpr const TCHAR* Platforms[] = {TEXT("Windows"), TEXT("Linux"), TEXT("Mac"), TEXT("IOS"), TEXT("Android")};

/// Author-specified LOD build properties.
enum ELayout : uint8
{
	/// Retain all 32 bits of each UV component.
	FullUV = 1,
	/// Use high-precision tangents.
	PreciseTangents = 2,
	/// Preserve the legacy truncated half-float UV conversion.
	TruncateUV = 4,
	/// Preserve 16-bit source weights in the target buffer.
	PreciseWeights = 8,
	/// Derive connectivity for mesh deformation.
	HalfEdges = 16
};

/// Author-specified draw properties for one section.
enum ESectionFlags : uint8
{
	/// Recompute tangents after deformation.
	Recompute = 1,
	/// Participate in shadow rendering.
	Shadows = 2,
	/// Include this material section in ray tracing geometry.
	RayTracing = 4,
	/// Suppress this section in the visible draw list.
	Disabled = 8
};

/// Mesh-wide counts used to validate the section references.
struct FHeader
{
	/// Number of imported detail levels, highest resolution first.
	int32 LodCount = 0;
	/// Number of bones including virtual bones.
	int32 BoneCount = 0;
	/// Number of material slots.
	int32 MaterialCount = 0;
	/// Mesh-wide morph count, including targets with empty LODs.
	int32 MorphCount = 0;
	/// Number of clothing assets available for section mappings.
	int32 ClothCount = 0;
	/// Additional minimum LOD on the mobile renderer on a desktop.
	int32 MobileBias = 0;
	/// One when the mesh declares a color buffer.
	uint8 HasColors = 0;

	/** @brief Transfers the common descriptor and checks field ranges.
	 * @param Ar Persistent little-endian archive.
	 * @return False for truncated or invalid metadata.
	 */
	bool Serialize(FArchive& Ar)
	{
		Ar << LodCount << BoneCount << MaterialCount << MorphCount << ClothCount << MobileBias << HasColors;
		return !Ar.IsError() && LodCount > 0 && LodCount <= MaxLods && BoneCount > 0 && BoneCount <= MAX_uint16 &&
		       MaterialCount > 0 && MaterialCount <= MAX_uint16 && MorphCount >= 0 && MorphCount <= 4096 &&
		       ClothCount >= 0 && ClothCount <= MAX_int16 && MobileBias >= 0 && MobileBias <= 255 && HasColors <= 1;
	}
};

/// Optional per-platform LOD streaming policy.
struct FStreaming
{
	/// Each platform stores zero, a streamed LOD count or HostDefault.
	uint8 Limits[UE_ARRAY_COUNT(Platforms)]{};

	/** @brief Checks for a streaming request on any target.
	 * @return True for an explicit count or an inherited policy.
	 */
	bool IsRequested() const
	{
		for (uint8 Limit : Limits)
		{
			if (Limit)
			{
				return true;
			}
		}
		return false;
	}

	/** @brief Transfers one limit per platform in wire order.
	 * @param Ar Archive positioned immediately after the header.
	 * @param Header Validated mesh counts.
	 * @return False on truncation or a noncanonical streaming policy.
	 * @post The coarsest LOD always remains resident on success.
	 */
	bool Serialize(FArchive& Ar, const FHeader& Header)
	{
		if (Header.LodCount < 2 || Header.LodCount > MaxLods)
		{
			return false;
		}
		for (uint8& Limit : Limits)
		{
			Ar << Limit;
			if (Ar.IsError() || (Limit != HostDefault && Limit >= Header.LodCount))
			{
				return false;
			}
		}
		return IsRequested();
	}
};

/// Per-platform streaming and per-LOD skin weight limits.
struct FMeshPolicy
{
	/// Only present when the resource supports LOD streaming.
	FStreaming Streaming;
	/// Zero inherits the host project limit. Positive values override it.
	uint8 Influences[MaxLods]{};
	/// Conservative bound on section widths for each LOD.
	uint8 Width[MaxLods]{};

	/** @brief Transfers the policy between the mesh header and parents.
	 * @param Ar Input or output archive.
	 * @param Header Validated mesh descriptor.
	 * @param Revision Skeletal mesh slot revision.
	 * @return False if the revision or any limit is invalid.
	 * @details Legacy slots already contain the authored weight counts.
	 * Apply only device limits to these slots.
	 */
	bool Serialize(FArchive& Ar, const FHeader& Header, uint32 Revision)
	{
		if (Header.LodCount < 1 || Header.LodCount > MaxLods ||
		    (Revision != Version && Revision != StreamableVersion && Revision != InfluenceVersion &&
		     Revision != StreamableInfluenceVersion) ||
		    (HasStreaming(Revision) && !Streaming.Serialize(Ar, Header)))
		{
			return false;
		}
		for (int32 Index = 0; Index < Header.LodCount; ++Index)
		{
			if (Revision == Version || Revision == StreamableVersion)
			{
				Influences[Index] = MaxVertexInfluences;
				Width[Index] = MaxVertexInfluences;
				continue;
			}
			Ar << Influences[Index] << Width[Index];
			if (Ar.IsError() || Influences[Index] > MaxVertexInfluences || !Width[Index] ||
			    Width[Index] > MaxVertexInfluences)
			{
				return false;
			}
		}
		return !Ar.IsError();
	}
};

/// LOD stream dimensions and resource build settings.
struct FLod
{
	/// Size of the source vertex domain.
	int32 Vertices = 0;
	/// Number of consecutive draw sections.
	int32 Sections = 0;
	/// Number of UV vectors per vertex.
	int32 Channels = 0;
	/// Requested position quantization error, in microns.
	float MorphTolerance = 0;
	/// Combination of ELayout properties.
	uint8 Layout = 0;

	/** @brief Checks dimensions before processing variable-length arrays.
	 * @param Ar Archive immediately before the LOD descriptor.
	 * @return False when the record is incomplete or outside the portable format.
	 */
	bool Serialize(FArchive& Ar)
	{
		Ar << Vertices << Sections << Channels << MorphTolerance << Layout;
		return !Ar.IsError() && Vertices > 0 && Vertices <= MaxVertices && Sections > 0 && Sections <= MaxSections &&
		       Channels > 0 && Channels <= 8 && MorphTolerance >= 0.01f && MorphTolerance <= 10000.f &&
		       (Layout & ~(FullUV | PreciseTangents | TruncateUV | PreciseWeights | HalfEdges)) == 0;
	}
};

/// Contiguous LOD section with its own bone palette.
struct FSection
{
	/// Index into the authored material slot array.
	uint16 Material = 0;
	/// Number of vertices for this section in the LOD vertex stream.
	int32 Vertices = 0;
	/// Number of triangle triples from the LOD index stream.
	uint32 Triangles = 0;
	/// Requested maximum nonzero influences for any vertex.
	int32 Influences = 0;
	/// Combination of ESectionFlags.
	uint8 Flags = 0;
	/// Recompute tangent blending mask channel.
	uint8 Mask = 0;
	/// Optional mesh clothing asset index, or INDEX_NONE.
	int16 ClothIndex = INDEX_NONE;
	/// Identifier of the cloth simulation data.
	FGuid ClothGuid;
	/// Clothing asset LOD index, or INDEX_NONE.
	int32 ClothLod = INDEX_NONE;

	/** @brief Transfers a section and checks its mesh references.
	 * @param Ar Archive at the start of this section.
	 * @param Mesh Previously validated mesh header.
	 * @return False for inconsistent draw or clothing metadata.
	 */
	bool Serialize(FArchive& Ar, const FHeader& Mesh)
	{
		Ar << Material << Vertices << Triangles << Influences << Flags << Mask << ClothIndex << ClothGuid << ClothLod;
		const bool bUnbound = ClothIndex == INDEX_NONE && !ClothGuid.IsValid() && ClothLod == INDEX_NONE;
		const bool bBound = ClothIndex >= 0 && ClothIndex < Mesh.ClothCount && ClothGuid.IsValid() && ClothLod >= 0 &&
		                    ClothLod < MaxLods;
		return !Ar.IsError() && Material < Mesh.MaterialCount && Vertices > 0 && Vertices <= MaxVertices &&
		       Triangles <= MaxIndices / 3 && Influences > 0 && Influences <= MaxVertexInfluences && Mask <= 3 &&
		       (Flags & ~(Recompute | Shadows | RayTracing | Disabled)) == 0 && (bUnbound || bBound);
	}
};
} // namespace ModContent::SkeletalMeshIR
