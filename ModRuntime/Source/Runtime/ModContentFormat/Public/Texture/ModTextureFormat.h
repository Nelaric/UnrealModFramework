// Copyright (c) 2026 Nelaric Contributors
/** @file ModTextureFormat.h
 * @brief Describes the raw mip stream shared by the portable texture
 * compiler and native texture builder.
 * @details The slot contains the fixed-width description followed by tightly
 * packed mip planes, largest first.
 * No RHI, platform tiling, bulk addresses or compression formats are
 * embedded in this stream.
 */
#pragma once

#include "CoreMinimal.h"

/// Platform-independent texture inputs for the Texture resource slot.
namespace ModContent::Texture
{
/** @brief Version two allows the target to stream ordinary 2D mips.
 * @details Both versions store the same complete pyramid. Version one
 * keeps ordinary mips resident and retains its virtual texture protocol.
 */
inline constexpr uint32 StreamableVersion = 2;

/// Shapes with distinct slice and mip rules.
enum class EShape : uint8
{
	/// One two-dimensional image.
	Plane,
	/// Consecutive equally sized images.
	Array,
	/// Six cube faces.
	Cube,
	/// A sequence of complete six-face cubes.
	CubeArray,
	/// Depth reduces with width and height at every mip.
	Volume
};

/// Channel semantics used to select an available GPU encoding.
enum class EUsage : uint8
{
	/// Preserve the original precision without block compression.
	Raw,
	/// RGB color or masks without an alpha requirement.
	RGB,
	/// Four independent channels, including alpha.
	RGBA,
	/// Tangent-space normal with reconstructed Z.
	Normal,
	/// Single red channel suitable for block compression.
	Scalar,
	/// Exact source copy for CPU sampling plus a small GPU placeholder.
	CPU
};

/** @brief Largest portable texture edge in texels. The runtime also applies
 * its device limit.
 */
inline constexpr int32 MaxEdge = 16384;
/** @brief Largest layer count or volume depth, bounded before computing plane
 * lengths.
 */
inline constexpr int32 MaxSlices = 2048;
/// Maximum number of resolution levels from MaxEdge down to one texel.
inline constexpr int32 MaxLevels = 15;

/** @brief Fixed-width metadata. Raw format and gamma use UE ImageCore's
 * versioned, platform-neutral values.
 */
struct FDescription
{
	/// Width in pixels at level zero.
	int32 Width = 0;
	/// Height in pixels at level zero.
	int32 Height = 0;
	/// Face count, array length or initial depth.
	int32 Slices = 1;
	/// Count of tightly packed mip layers.
	int32 Levels = 0;
	/// Number of highest resolution mips excluded by the asset.
	int32 LodBias = 0;
	/// Geometry of the mip planes.
	EShape Shape = EShape::Plane;
	/// Semantic channel layout.
	EUsage Usage = EUsage::Raw;
	/// Numeric ERawImageFormat from the declared host engine protocol.
	uint8 Format = 0;
	/// Numeric EGammaSpace for these pixels.
	uint8 Gamma = 0;
	/// Inner width of a virtual tile, zero for ordinary resources.
	uint16 TileSize = 0;
	/// Texels sampled outside each virtual tile edge.
	uint8 Border = 0;
	/// Horizontal texture addressing mode, relevant to virtual borders only.
	uint8 AddressX = 0;
	/// Vertical texture addressing mode, relevant to virtual borders only.
	uint8 AddressY = 0;

	/** @brief Transfers fixed-width fields in canonical order, excluding
	 * structure padding.
	 * @param Ar Little-endian archive supplied by the compiler or builder.
	 * @validation The reader checks all fields and payload sizes before using
	 * pixel values.
	 */
	void Serialize(FArchive& Ar)
	{
		Ar << Width << Height << Slices << Levels << LodBias << Shape << Usage << Format << Gamma;
		Ar << TileSize << Border << AddressX << AddressY;
	}

	/** @brief Checks shape and dimension constraints before multiplying the
	 * component counts.
	 * @return True when all mip dimensions are representable and this shape owns
	 * a valid slice count.
	 */
	bool HasValidDimensions() const
	{
		if (Width < 1 || Width > MaxEdge || Height < 1 || Height > MaxEdge || Slices < 1 || Slices > MaxSlices ||
		    Levels < 1 || Levels > MaxLevels || LodBias < 0 || LodBias >= Levels)
		{
			return false;
		}
		const int32 Largest = FMath::Max3(Width, Height, Shape == EShape::Volume ? Slices : 1);
		if (Levels > 1 + static_cast<int32>(FMath::FloorLog2(static_cast<uint32>(Largest))))
		{
			return false;
		}
		if (TileSize)
		{
			if (Shape != EShape::Plane || Usage == EUsage::CPU || TileSize < 16 || TileSize > 1024 ||
			    !FMath::IsPowerOfTwo(static_cast<uint32>(TileSize)) || Border > 8 || Border % 2 || AddressX > 2 ||
			    AddressY > 2 || (Largest >> (Levels - 1)) != 1)
			{
				return false;
			}
		}
		else if (Border != 0 || AddressX != 0 || AddressY != 0)
		{
			return false;
		}
		switch (Shape)
		{
		case EShape::Plane:
			return Slices == 1;
		case EShape::Array:
			return Slices <= 512;
		case EShape::Cube:
			return Slices == 6 && Width == Height;
		case EShape::CubeArray:
			return Slices % 6 == 0 && Width == Height;
		case EShape::Volume:
			return Width <= MaxSlices && Height <= MaxSlices;
		default:
			return false;
		}
	}

	/** @brief Returns the logical number of complete images at a level.
	 * @param Level Zero-based level less than Levels.
	 * @pre HasValidDimensions succeeded.
	 * @return Array or face count, or current volume depth.
	 */
	int32 PlaneCount(int32 Level) const
	{
		return Shape == EShape::Volume ? FMath::Max(Slices >> Level, 1) : Slices;
	}
};

/** @brief Checks whether the pyramid can have a streamed mip prefix.
 * @param Desc Portable texture metadata before target mip limits.
 * @return True for an ordinary power-of-two GPU plane with at least
 * two mip levels remaining after the authored LOD bias.
 */
inline bool IsStreamable(const FDescription& Desc)
{
	return Desc.HasValidDimensions() && Desc.Shape == EShape::Plane && Desc.Usage < EUsage::CPU && !Desc.TileSize &&
	       Desc.Levels - Desc.LodBias >= 2 && FMath::IsPowerOfTwo(static_cast<uint32>(Desc.Width)) &&
	       FMath::IsPowerOfTwo(static_cast<uint32>(Desc.Height));
}
} // namespace ModContent::Texture
