// Copyright (c) 2026 Nelaric Contributors
/** @file ModPhysicsFormat.h
 * @brief Geometry shared between the author SDK and runtime collision
 * builders.
 * @details Each array has a bounded element count followed by scalar
 * coordinates or indices.
 * The body format retains original triangle order for material and hit-UV
 * lookup.
 */
#pragma once

#include "CoreMinimal.h"
#include <type_traits>

/// Portable collision descriptors for target geometry builders.
namespace ModContent::Collision
{
/// Maximum bytes occupied by the geometry of a single collision object.
inline constexpr int32 MaxGeometryBytes = 128 * 1024 * 1024;
/// Maximum vertices per triangle mesh or navigation buffer.
inline constexpr int32 MaxVertices = 1024 * 1024;
/// Maximum source triangles per mesh.
inline constexpr int32 MaxTriangles = 1024 * 1024;
/// Type of target payload that follows a collision slot header.
enum class EShape : uint8
{
	/// Body space hulls and triangle meshes for Chaos.
	Body,
	/// Navigation geometry with convex shape boundaries.
	Navigation
};

/// Body setup geometry in source order. Primitives remain in properties.
struct FBody
{
	/// Convex clouds in body space, including any requested mirror variants.
	TArray<TArray<FVector>> Hulls;
	/// Triangle positions in the source collision provider's coordinate system.
	TArray<FVector3f> Positions;
	/// Indices before physics winding conversion, three per face.
	TArray<int32> Indices;
	/// Optional material per source face.
	TArray<uint16> Materials;
	/// Per-vertex coordinates for UV-from-hit queries.
	TArray<TArray<FVector2D>> UVs;
	/// Whether to exchange the first two corners of every face.
	bool bFlip = false;
	/// Asset-level UV request independent of project-wide hit-query settings.
	bool bHitUV = false;
	/// Whether to return the reordered face map to the body setup.
	bool bFaceRemap = false;
	/// Explicit trace rule, or zero when the target's default must be resolved.
	uint8 TraceMode = 0;
};

/// Triangulated navigation surfaces and per-shape positions in local space.
struct FNavigation
{
	/// Vertices of the independent triangles.
	TArray<FVector> Vertices;
	/// Indices into Vertices, three per face.
	TArray<int32> Triangles;
	/// Concatenated shape vertices.
	TArray<FVector> ConvexVertices;
	/// Indices into ConvexVertices.
	TArray<int32> ConvexTriangles;
	/// First vertex of each shape in ConvexVertices.
	TArray<int32> ShapeStarts;
};

/** @brief Transfers a bounded scalar or coordinate buffer.
 * @tparam T Index or coordinate type used in the portable format.
 * @param Ar Memory archive using the current UE coordinate width.
 * @param Items Input when saving, owned storage when loading.
 * @param Limit Maximum element count for this field.
 * @return False before allocating an out-of-bounds array. Discard the
 * enclosing record on failure.
 */
template <typename T> bool Transfer(FArchive& Ar, TArray<T>& Items, int32 Limit)
{
	int32 Count = Items.Num();
	Ar << Count;
	if (Ar.IsError() || Count < 0 || Count > Limit)
	{
		return false;
	}
	if (Ar.IsLoading())
	{
		// Every permitted element uses a fixed number of scalar bytes in the current protocol.
		if (Ar.TotalSize() < Ar.Tell() || uint64(Count) * sizeof(T) > uint64(Ar.TotalSize() - Ar.Tell()))
		{
			return false;
		}
		Items.SetNumUninitialized(Count);
	}
	for (T& Value : Items)
	{
		if constexpr (std::is_same_v<T, FVector3f> || std::is_same_v<T, FVector>)
		{
			// Decode scalars before invoking vector diagnostics on untrusted coordinates.
			Ar << Value.X << Value.Y << Value.Z;
		}
		else if constexpr (std::is_same_v<T, FVector2D>)
		{
			Ar << Value.X << Value.Y;
		}
		else
		{
			Ar << Value;
		}
	}
	return !Ar.IsError() && Ar.Tell() <= MaxGeometryBytes;
}

/** @brief Checks and transfers triangle topology.
 * @tparam T Source position type.
 * @param Ar Collision record archive.
 * @param Positions Mesh positions to save or a destination array.
 * @param Indices Consecutive triples of indices into Positions.
 * @return False for invalid coordinates, incomplete triangles or dangling
 * references.
 */
template <typename T> bool TransferMesh(FArchive& Ar, TArray<T>& Positions, TArray<int32>& Indices)
{
	if (!Transfer(Ar, Positions, MaxVertices) || !Transfer(Ar, Indices, 3 * MaxTriangles) || Indices.Num() % 3)
	{
		return false;
	}
	for (const T& Point : Positions)
	{
		// Keep single-precision squared cross products finite in both the cooker and Chaos.
		if (Point.ContainsNaN() || Point.GetAbsMax() > 1.e8)
		{
			return false;
		}
	}
	for (int32 Index : Indices)
	{
		if (!Positions.IsValidIndex(Index))
		{
			return false;
		}
	}
	return true;
}

/** @brief Transfers the variable-length body shape and hit-query channels.
 * @param Ar Collision record archive positioned after the shape
 * discriminator.
 * @param Body Source geometry when writing or the decoded record on success.
 * @return False for unsupported flags, invalid geometry or inconsistent
 * channel lengths.
 */
inline bool TransferBody(FArchive& Ar, FBody& Body)
{
	uint8 Flags = uint8(Body.bFlip) | (uint8(Body.bHitUV) << 1) | (uint8(Body.bFaceRemap) << 2) | (Body.TraceMode << 3);
	int32 HullCount = Body.Hulls.Num();
	Ar << Flags << HullCount;
	if (Ar.IsError() || Flags > 31 || HullCount < 0 || HullCount > 2048)
	{
		return false;
	}
	Body.bFlip = (Flags & 1) != 0;
	Body.bHitUV = (Flags & 2) != 0;
	Body.bFaceRemap = (Flags & 4) != 0;
	Body.TraceMode = Flags >> 3;
	Body.Hulls.SetNum(HullCount);
	int32 RemainingPoints = 65536;
	for (TArray<FVector>& Hull : Body.Hulls)
	{
		if (!Transfer(Ar, Hull, FMath::Min(RemainingPoints, 4096)) || Hull.Num() < 4)
		{
			return false;
		}
		RemainingPoints -= Hull.Num();
		for (const FVector& Point : Hull)
		{
			if (Point.ContainsNaN() || Point.GetAbsMax() > 1.e8)
			{
				return false;
			}
		}
	}
	if (!TransferMesh(Ar, Body.Positions, Body.Indices) || Body.Indices.IsEmpty() != Body.Positions.IsEmpty() ||
	    !Transfer(Ar, Body.Materials, MaxTriangles) ||
	    (!Body.Materials.IsEmpty() && Body.Materials.Num() != Body.Indices.Num() / 3))
	{
		return false;
	}
	int32 Channels = Body.UVs.Num();
	Ar << Channels;
	if (Ar.IsError() || Channels < 0 || Channels > 8 || (Body.Positions.IsEmpty() && Channels != 0))
	{
		return false;
	}
	Body.UVs.SetNum(Channels);
	for (TArray<FVector2D>& Channel : Body.UVs)
	{
		if (!Transfer(Ar, Channel, Body.Positions.Num()) || Channel.Num() != Body.Positions.Num())
		{
			return false;
		}
		for (const FVector2D& UV : Channel)
		{
			if (UV.ContainsNaN())
			{
				return false;
			}
		}
	}
	return !Body.Hulls.IsEmpty() || !Body.Indices.IsEmpty();
}

/** @brief Checks both navigation buffers and shape spans.
 * @param Ar Collision record archive positioned after the shape
 * discriminator.
 * @param Geometry Source geometry when writing or the decoded record on
 * success.
 * @return False on invalid geometry or unordered shape offsets.
 */
inline bool TransferNavigation(FArchive& Ar, FNavigation& Geometry)
{
	if (!TransferMesh(Ar, Geometry.Vertices, Geometry.Triangles) ||
	    !TransferMesh(Ar, Geometry.ConvexVertices, Geometry.ConvexTriangles) ||
	    !Transfer(Ar, Geometry.ShapeStarts, 65536))
	{
		return false;
	}
	int32 Last = 0;
	for (int32 Offset : Geometry.ShapeStarts)
	{
		// Empty shapes may share a boundary at the end of the array.
		if (Offset < Last || Offset > Geometry.ConvexVertices.Num())
		{
			return false;
		}
		Last = Offset;
	}
	return Geometry.ShapeStarts.IsEmpty() || Geometry.ShapeStarts[0] == 0;
}
} // namespace ModContent::Collision
