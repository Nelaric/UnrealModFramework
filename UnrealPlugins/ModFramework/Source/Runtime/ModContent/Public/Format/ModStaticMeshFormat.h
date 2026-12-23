// Copyright (c) 2026 Nelaric Contributors
/** @file ModStaticMeshFormat.h
 * @brief Shared, pointer-free static mesh semantics for the author and game.
 * @details The author resolves reductions and generated UVs once. The game
 * derives native buffers,
 * sampling tables and optional rendering features after validating each
 * record.
 */
#pragma once

#include "CoreMinimal.h"
#include "Containers/StringConv.h"

/** @brief Versioned static mesh slot protocol. No field stores a native
 * buffer stride or process name index.
 */
namespace ModContent::StaticMeshIR
{
/// Select the maximum number of streamed LODs from the host's LOD group.
inline constexpr uint8 GroupDefault = 255;
/** @brief Hard limit in bytes for one mesh representation, including
 * auxiliary records.
 */
inline constexpr int32 MaxBytes = 256 * 1024 * 1024;
/// Maximum number of static mesh LODs.
inline constexpr int32 MaxLods = 8;
/// Maximum distinct UV channels per vertex.
inline constexpr int32 MaxUvs = 8;
/// Scalar parameters of the UE 5.6 SpeedTree wind profile.
inline constexpr int32 WindParameterCount = 333;
/// Archive booleans after the wind curves, in UE option order.
inline constexpr int32 WindOptionCount = 28;
/// Number of section or material descriptors accepted for one LOD.
inline constexpr int32 MaxSections = 65535;
/// Per-LOD cap for temporary vertex arrays in the worker.
inline constexpr int32 MaxVertices = 2 * 1024 * 1024;
/// Maximum number of index entries for a single LOD.
inline constexpr int32 MaxIndices = 12 * 1024 * 1024;
/// The authored platform overrides are stored in this fixed order.
inline constexpr const TCHAR* Platforms[] = {TEXT("Windows"), TEXT("Linux"), TEXT("Mac"), TEXT("IOS"), TEXT("Android")};

/** @brief Mesh-wide build controls, independent of runtime support for
 * individual features.
 */
enum EMeshFlags : uint8
{
	/// LOD lighting data is shared.
	SharedLighting = 1,
	/// Area-weighted sampling tables are needed.
	Sampling = 2,
	/// Use the rendering geometry as a ray tracing proxy where supported.
	RayTracing = 4,
	/// The author supplied a complete fallback alongside a Nanite hierarchy.
	Fallback = 8
};

/// Requested layout of the attributes and additional indices.
enum ELayout : uint8
{
	/// Preserve single precision texture coordinates.
	FullUV = 1,
	/// Use 16 bits for each component of the tangent basis.
	HighTangents = 2,
	/// Include a color stream.
	Colors = 4,
	/// Build reversed winding for mirrored instances.
	Reversed = 8,
	/// Retain a separate depth pass index stream.
	Depth = 16
};

/** @brief Rendering and collision semantics attached to the triangles of a
 * single section.
 */
enum ESectionFlags : uint8
{
	/// Include this section when constructing collision.
	Collision = 1,
	/// Include this section in shadow passes.
	Shadow = 2,
	/// Ray tracing treats this section as opaque.
	Opaque = 4,
	/// This section contributes to ray tracing.
	Visible = 8,
	/// This section contributes to lighting from distance fields.
	DistanceLighting = 16
};

/// Fixed-size mesh metadata. All LODs use the same material slot table.
struct FHeader
{
	/// Unextended render bounds in local coordinates.
	FBoxSphereBounds Bounds{ForceInit};
	/// Mask of EMeshFlags.
	uint8 Flags = 0;
	/// Number of referenced material slots, bounded by MaxSections.
	int32 MaterialCount = 0;
	/// Number of LODs including the highest resolution.
	int32 LodCount = 0;
	/// Additional bias when using a mobile renderer on desktop.
	int32 MobileBias = 0;

	/** @brief Transfers the fixed mesh header and checks its structural bounds.
	 * @param Ar Canonical little-endian resource archive.
	 * @return False on I/O or range error. Discard the partial record.
	 */
	bool Serialize(FArchive& Ar)
	{
		Ar << Bounds << Flags << MaterialCount << LodCount << MobileBias;
		return !Ar.IsError() && (Flags & ~(SharedLighting | Sampling | RayTracing | Fallback)) == 0 &&
		       MaterialCount >= 0 && MaterialCount <= MaxSections && LodCount > 0 && LodCount <= MaxLods &&
		       MobileBias >= 0 && MobileBias <= 255 && !Bounds.ContainsNaN() && Bounds.BoxExtent.GetMin() >= 0 &&
		       Bounds.SphereRadius >= 0;
	}
};

/// A single geometrical level of detail and its independent settings.
struct FLod
{
	/// Local source bounds before reduction.
	FBoxSphereBounds SourceBounds{ForceInit};
	/// Transition thresholds in Platforms order.
	float ScreenSizes[UE_ARRAY_COUNT(Platforms)]{};
	/// Geometric deviation in local units.
	float MaxDeviation = 0;
	/// Mask of ELayout.
	uint8 Layout = 0;
	/// Number of UV pairs per vertex.
	uint8 UvCount = 0;
	/// Number of following section records.
	int32 SectionCount = 0;
	/// Number of following semantic vertices.
	int32 VertexCount = 0;
	/// Number of triangular index references.
	int32 IndexCount = 0;

	/** @brief Transfers the LOD header and bounds the allocation implied by its
	 * counts.
	 * @param Ar Resource archive with a known total size on load.
	 * @return False for unsupported geometry or truncated attribute arrays.
	 */
	bool Serialize(FArchive& Ar)
	{
		Ar << SourceBounds << MaxDeviation << Layout << UvCount << SectionCount << VertexCount << IndexCount;
		for (float& Size : ScreenSizes)
		{
			Ar << Size;
			if (!FMath::IsFinite(Size) || Size < 0)
			{
				return false;
			}
		}
		if (Ar.IsError() || SourceBounds.ContainsNaN() || SourceBounds.BoxExtent.GetMin() < 0 ||
		    SourceBounds.SphereRadius < 0 || !FMath::IsFinite(MaxDeviation) || MaxDeviation < 0 ||
		    (Layout & ~(FullUV | HighTangents | Colors | Reversed | Depth)) || UvCount == 0 || UvCount > MaxUvs ||
		    SectionCount < 1 || SectionCount > MaxSections || VertexCount < 1 || VertexCount > MaxVertices ||
		    IndexCount < 3 || IndexCount > MaxIndices || IndexCount % 3 != 0)
		{
			return false;
		}
		// Each vertex carries four float3 vectors and the active UV pairs, with optional linear byte color.
		const int64 Stride = 48 + 8 * UvCount + ((Layout & Colors) ? 4 : 0);
		const int64 Size = SectionCount * 13LL + VertexCount * Stride + IndexCount * 4LL;
		return Size <= (Ar.IsLoading() ? Ar.TotalSize() : MaxBytes) - Ar.Tell();
	}
};

/// Contiguous material group within a LOD's index array.
struct FSection
{
	/// Zero-based index into the material table.
	int32 MaterialIndex = 0;
	/// First triangle index, in index entries.
	uint32 FirstIndex = 0;
	/// Number of triangles using this section.
	uint32 TriangleCount = 0;
	/// Mask of ESectionFlags.
	uint8 Flags = 0;

	/** @brief Transfers the section and checks its material and index range.
	 * @param Ar Resource input or output.
	 * @param Mesh Parent mesh header.
	 * @param Lod Validated LOD owning the section.
	 * @return False for an empty section, missing slot, unknown flags or invalid
	 * range.
	 */
	bool Serialize(FArchive& Ar, const FHeader& Mesh, const FLod& Lod)
	{
		Ar << MaterialIndex << FirstIndex << TriangleCount << Flags;
		return !Ar.IsError() && MaterialIndex >= 0 && MaterialIndex < FMath::Max(1, Mesh.MaterialCount) &&
		       (Flags & ~(Collision | Shadow | Opaque | Visible | DistanceLighting)) == 0 && FirstIndex % 3 == 0 &&
		       TriangleCount > 0 && FirstIndex + uint64(TriangleCount) * 3 <= uint32(Lod.IndexCount);
	}
};

/** @brief Transfers one decomposed vertex without serializing any type's
 * native padding.
 * @tparam TVertex Vertex with position, tangent basis, UV array and color.
 * @param Ar Resource input or output.
 * @param Lod Validated vertex layout.
 * @param V Decomposed vertex, initialized by the caller on save.
 * @return False for nonfinite values or data outside the representable range
 * of the chosen layout.
 */
template <typename TVertex> bool TransferVertex(FArchive& Ar, const FLod& Lod, TVertex& V)
{
	Ar << V.Position << V.TangentX << V.TangentY << V.TangentZ;
	if (V.Position.ContainsNaN() || V.Position.GetAbsMax() > 1.e9f || V.TangentX.ContainsNaN() ||
	    V.TangentY.ContainsNaN() || V.TangentZ.ContainsNaN() || V.TangentX.GetAbsMax() > 1.01f ||
	    V.TangentY.GetAbsMax() > 1.05f || V.TangentZ.GetAbsMax() > 1.01f)
	{
		return false;
	}
	for (int32 Channel = 0; Channel < Lod.UvCount; ++Channel)
	{
		FVector2f& UV = V.UVs[Channel];
		Ar << UV;
		if (UV.ContainsNaN() || (!(Lod.Layout & FullUV) && UV.GetAbsMax() > 65504.f))
		{
			return false;
		}
	}
	if (Lod.Layout & Colors)
	{
		Ar << V.Color.R << V.Color.G << V.Color.B << V.Color.A;
	}
	else
	{
		V.Color = FColor::White;
	}
	return !Ar.IsError();
}

/** @brief Transfers an explicitly bounded byte array without calling an
 * allocating archive operator.
 * @param Ar Portable mesh archive, already limited to MaxBytes.
 * @param Bytes Contents to write or overwrite.
 * @param Limit Maximum bytes for this field.
 * @return False on invalid length, overflow or short read.
 */
inline bool TransferBytes(FArchive& Ar, TArray<uint8>& Bytes, int32 Limit)
{
	int32 Count = Bytes.Num();
	Ar << Count;
	if (Ar.IsError() || Count < 0 || Count > Limit || Count > (Ar.IsLoading() ? Ar.TotalSize() : MaxBytes) - Ar.Tell())
	{
		return false;
	}
	if (Ar.IsLoading())
	{
		Bytes.SetNumUninitialized(Count);
	}
	if (Count)
	{
		Ar.Serialize(Bytes.GetData(), Count);
	}
	return !Ar.IsError();
}

/** @brief LOD group and streaming intent following the mesh header.
 * @details The full LOD pyramid follows this record. The game applies
 * its own group settings when deciding which LODs to stream.
 */
struct FStreaming
{
	/// Lowercase LOD group key, including "none" for the default group.
	FString Group;
	/// Streamable LOD counts or GroupDefault, in Platforms order.
	uint8 Limits[UE_ARRAY_COUNT(Platforms)]{};

	/** @brief Reports whether a platform allows deferred LOD loading.
	 * @return True if any platform allows streaming or inherits the group.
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

	/** @brief Transfers a bounded group name and the per-platform limits.
	 * @param Ar Portable stream positioned immediately after the header.
	 * @param Header Validated descriptor of the mesh.
	 * @return False on invalid encoding, truncation or inconsistent limits.
	 * @post On success at least the coarsest LOD stays resident.
	 */
	bool Serialize(FArchive& Ar, const FHeader& Header)
	{
		if (Header.LodCount < 1 || Header.LodCount > MaxLods)
		{
			return false;
		}
		TArray<uint8> Bytes;
		if (Ar.IsSaving())
		{
			if (Group.IsEmpty() || Group.Len() >= NAME_SIZE)
			{
				return false;
			}
			const FTCHARToUTF8 Encoded(*Group, Group.Len());
			Bytes.Append(reinterpret_cast<const uint8*>(Encoded.Get()), Encoded.Length());
		}
		if (!TransferBytes(Ar, Bytes, 4 * NAME_SIZE) || Bytes.IsEmpty() || Bytes.Contains(0))
		{
			return false;
		}

		// Conversion can replace invalid code points. Reject lossy keys
		// before they can select another group in the host configuration.
		const FUTF8ToTCHAR Decoded(reinterpret_cast<const ANSICHAR*>(Bytes.GetData()), Bytes.Num());
		if (Ar.IsLoading())
		{
			const FTCHARToUTF8 Encoded(Decoded.Get(), Decoded.Length());
			if (Encoded.Length() != Bytes.Num() || FMemory::Memcmp(Encoded.Get(), Bytes.GetData(), Bytes.Num()) != 0)
			{
				return false;
			}
			Group = FString(Decoded.Length(), Decoded.Get());
		}
		else if (Decoded.Length() != Group.Len() || FMemory::Memcmp(Decoded.Get(), *Group, Group.Len() * sizeof(TCHAR)))
		{
			return false;
		}
		if (Group.Len() >= NAME_SIZE || !Group.Equals(Group.ToLower(), ESearchCase::CaseSensitive) ||
		    !FName::IsValidXName(*Group, INVALID_NAME_CHARACTERS TEXT("=")))
		{
			return false;
		}

		for (uint8& Limit : Limits)
		{
			Ar << Limit;
			if (Ar.IsError() || (Limit != GroupDefault && Limit >= Header.LodCount))
			{
				return false;
			}
		}
		return Header.LodCount > 1 || !IsRequested();
	}
};

/// One surface cache card expressed by its local basis and extents.
struct FCard
{
	/// Local card center.
	FVector3f Origin{};
	/// Unit vectors of the card frame.
	FVector3f X{}, Y{}, Z{};
	/// Half size on each axis.
	FVector3f Extent{};
	/// Signed axis convention of the closest coordinate direction.
	uint8 Direction = 0;

	/** @brief Transfers a card and validates its finite coordinate frame.
	 * @param Ar Portable input or output stream.
	 * @return True for a valid direction and a nondegenerate orthonormal frame.
	 */
	bool Serialize(FArchive& Ar)
	{
		Ar << Direction << Origin << Extent << X << Y << Z;
		return !Ar.IsError() && Direction < 6 && !Origin.ContainsNaN() && !Extent.ContainsNaN() &&
		       Extent.GetMin() >= 0 && X.IsNormalized() && Y.IsNormalized() && Z.IsNormalized() &&
		       FMath::Abs(X | Y) < 0.001f && FMath::Abs(Z | X) < 0.001f && FMath::Abs(Z | Y) < 0.001f;
	}
};

/** @brief One sparse field level with its independent brick indices and
 * quantized scalar samples.
 */
struct FFieldMip
{
	/// Number of G8 samples in a UE 5.6 distance brick.
	static constexpr int32 BrickBytes = 8 * 8 * 8;
	/// Brick indirection extent.
	FIntVector Dimensions{};
	/// Scale component of object-space to virtual texture conversion.
	FVector3f Scale{};
	/// Offset component of object-space to virtual texture conversion.
	FVector3f Add{};
	/// Transform from normalized G8 samples to signed volume distances.
	FVector2f DistanceScaleBias{};
	/// Flattened index table with a UINT32_MAX sentinel for unpopulated cells.
	TArray<uint32> Cells;
	/// Flat, contiguous 8x8x8 G8 brick samples.
	TArray<uint8> Samples;

	/** @brief Transfers an independent distance level and validates all
	 * indirection entries.
	 * @param Ar Canonical input or output archive.
	 * @return False if counts, dimensions or sample references disagree.
	 */
	bool Serialize(FArchive& Ar)
	{
		Ar << Dimensions << Scale << Add << DistanceScaleBias;
		if (Ar.IsError() || Dimensions.GetMin() <= 0 || Dimensions.GetMax() > 1024 || Scale.ContainsNaN() ||
		    Scale.GetMin() <= 0 || Add.ContainsNaN() || DistanceScaleBias.ContainsNaN())
		{
			return false;
		}
		const int64 CellCount = int64(Dimensions.X) * Dimensions.Y * Dimensions.Z;
		if (CellCount * 4 > (Ar.IsLoading() ? Ar.TotalSize() : MaxBytes) - Ar.Tell())
		{
			return false;
		}
		if (Ar.IsLoading())
		{
			Cells.SetNumUninitialized(static_cast<int32>(CellCount));
		}
		if (Cells.Num() != CellCount)
		{
			return false;
		}
		for (uint32& Cell : Cells)
		{
			Ar << Cell;
		}
		if (!TransferBytes(Ar, Samples, MaxBytes) || Samples.Num() % BrickBytes)
		{
			return false;
		}
		const uint32 BrickCount = Samples.Num() / BrickBytes;
		return BrickCount <= CellCount &&
		       !Cells.ContainsByPredicate([BrickCount](uint32 Cell)
		                                  { return Cell != MAX_uint32 && Cell >= BrickCount; });
	}
};
} // namespace ModContent::StaticMeshIR
