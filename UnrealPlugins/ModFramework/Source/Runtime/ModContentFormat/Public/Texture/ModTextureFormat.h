// Copyright (c) 2026 Nelaric Contributors
/** @file ModTextureFormat.h
 * @brief Describes the raw mip stream shared by the portable texture
 * compiler and native texture builder.
 * @details The slot contains a bounded description followed by tightly
 * packed planes in block order, largest mip first in each block.
 * No RHI, platform tiling, bulk addresses or compression formats are
 * embedded in this stream.
 */
#pragma once

#include "CoreMinimal.h"
#include "ModTextureMipLayout.h"
#include "ModVirtualBlockLayout.h"

/// Platform-independent texture inputs for the Texture resource slot.
namespace ModContent::Texture
{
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

/** @brief Largest layer count or volume depth, bounded before computing plane
 * lengths.
 */
inline constexpr int32 MaxSlices = 2048;
/// Maximum number of resolution levels from MaxEdge down to one texel.
inline constexpr int32 MaxLevels = 15;

/** @brief Texture metadata. Raw format and gamma use UE ImageCore's
 * versioned, platform-neutral values.
 */
struct FDescription
{
	/// Width of the largest block in pixels at level zero.
	int32 Width = 0;
	/// Height of the largest block in pixels at level zero.
	int32 Height = 0;
	/// Face count, array length or initial depth.
	int32 Slices = 1;
	/// Count of tightly packed mip layers.
	int32 Levels = 0;
	/// Signed bias combined with the device group on multi-level textures.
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

	/// Device profile group name, empty for a single image.
	FString Group;
	/// The asset permits streaming when supported by its target.
	bool bStreamable = false;
	/// Use a high precision color codec when available.
	bool bHighQuality = false;
	/// Respect the device group's choice to disable mip generation.
	bool bInheritMips = false;
	/// Inherit the group's load policy instead of an explicit asset override.
	bool bInheritLoad = false;
	/// A non-VT device should use only the top mip of the source.
	bool bNoMips = false;
	/// Per-cell mip ranges for a multi-block virtual texture.
	FVirtualBlockLayout Blocks;

	/** @brief Transfers the native-independent mip header.
	 * @param Ar Little-endian archive supplied by the compiler or builder.
	 * @validation Rejects unknown flags and invalid group identifiers.
	 */
	void Serialize(FArchive& Ar)
	{
		Ar << Width << Height << Slices << Levels << LodBias << Shape << Usage << Format << Gamma;
		Ar << TileSize << Border << AddressX << AddressY;
		// Texture groups are engine enum identifiers, never display names.
		// Bound the name before reading any bytes or interning a symbol.
		ANSICHAR Name[64]{};
		if (Ar.IsSaving() && Group.Len() > static_cast<int32>(UE_ARRAY_COUNT(Name)))
		{
			Ar.SetError();
			return;
		}
		uint8 Length = static_cast<uint8>(Group.Len());
		uint8 Options = (bStreamable ? 1 : 0) | (bHighQuality ? 2 : 0) | (bInheritMips ? 4 : 0) |
		                (bInheritLoad ? 8 : 0) | (bNoMips ? 16 : 0);
		Ar << Options << Length;
		if (Ar.IsError() || Options > 31 || ((Options & 16) && (!TileSize || (Options & 4))) ||
		    Length > UE_ARRAY_COUNT(Name) ||
		    (Levels == 1 ? (Length || LodBias || (Options & ~2u)) : (!Length || Usage == EUsage::CPU)))
		{
			Ar.SetError();
			return;
		}
		if (Ar.IsSaving())
		{
			for (uint8 Index = 0; Index < Length; ++Index)
			{
				Name[Index] = static_cast<ANSICHAR>(Group[Index]);
			}
		}
		Ar.Serialize(Name, Length);
		for (uint8 Index = 0; Index < Length; ++Index)
		{
			const ANSICHAR C = Name[Index];
			if (!((C >= 'A' && C <= 'Z') || (C >= 'a' && C <= 'z') || (C >= '0' && C <= '9') || C == '_'))
			{
				Ar.SetError();
				return;
			}
		}
		if (Ar.IsLoading())
		{
			Group = FString(Length, Name);
			bStreamable = (Options & 1) != 0;
			bHighQuality = (Options & 2) != 0;
			bInheritMips = (Options & 4) != 0;
			bInheritLoad = (Options & 8) != 0;
			bNoMips = (Options & 16) != 0;
		}
		if ((TileSize ? !Blocks.Serialize(Ar, Width, Height, TileSize) : !Blocks.Cells.IsEmpty()) ||
		    (bStreamable && !Layout().CanStream()) ||
		    (Length && (!Group.StartsWith(TEXT("TEXTUREGROUP_"), ESearchCase::CaseSensitive) ||
		                Group == TEXT("TEXTUREGROUP_MAX"))))
		{
			Ar.SetError();
		}
	}

	/** @brief Checks shape and dimension constraints before multiplying the
	 * component counts.
	 * @return True when all mip dimensions are representable and this shape owns
	 * a valid slice count.
	 */
	bool HasValidDimensions() const
	{
		if (Width < 1 || Width > MaxEdge || Height < 1 || Height > MaxEdge || Slices < 1 || Slices > MaxSlices ||
		    Levels < 1 || Levels > MaxLevels || (Levels == 1 && LodBias != 0))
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
		else if (Border != 0 || AddressX != 0 || AddressY != 0 || !Blocks.Cells.IsEmpty())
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

	/** @brief Visits every stored mip plane range in wire order.
	 * @tparam TVisitor Callable accepting width, height and plane count.
	 * @param Visit Return false to stop on an invalid size or data span.
	 * @pre The header and its block layout have passed validation.
	 * @return True if all ranges were consumed.
	 */
	template <typename TVisitor> bool VisitMips(TVisitor&& Visit) const
	{
		if (Blocks.Cells.IsEmpty())
		{
			for (int32 Level = 0; Level < Levels; ++Level)
			{
				if (!Visit(FMath::Max(1, Width >> Level), FMath::Max(1, Height >> Level), PlaneCount(Level)))
				{
					return false;
				}
			}
			return true;
		}
		for (int32 Level = 0; Level < Blocks.PrimaryLevels; ++Level)
		{
			if (!Visit(FMath::Max(1, Blocks.PrimaryWidth >> Level), FMath::Max(1, Blocks.PrimaryHeight >> Level), 1))
			{
				return false;
			}
		}
		for (int32 Index = 0; Index < Blocks.Cells.Num(); ++Index)
		{
			const int32 End = (Index || Blocks.PrimaryLevels) ? Blocks.Join + 1 : Levels;
			for (int32 Level = Blocks.Cells[Index].Bias; Level < End; ++Level)
			{
				if (!Visit(FMath::Max(1, Width >> Level), FMath::Max(1, Height >> Level), 1))
				{
					return false;
				}
			}
		}
		for (int32 Level = 1; Level < Blocks.Levels - Blocks.Join; ++Level)
		{
			if (!Visit(FMath::Max(1, Blocks.TailWidth >> Level), FMath::Max(1, Blocks.TailHeight >> Level), 1))
			{
				return false;
			}
		}
		return true;
	}

	/** @brief Describes how this texture changes across levels.
	 * @return Original dimensions, before applying the device bias.
	 */
	FMipLayout Layout() const
	{
		return {Shape, Width, Height, Slices};
	}

	/** @brief Returns the logical number of complete images at a level.
	 * @param Level Zero-based level less than Levels.
	 * @pre HasValidDimensions succeeded.
	 * @return Array or face count, or current volume depth.
	 */
	int32 PlaneCount(int32 Level) const
	{
		return Layout().Planes(Level);
	}
};

/// Engine class for photometric light profiles.
inline constexpr TCHAR LightProfileClass[] = TEXT("TextureLightProfile");
/// Engine class for the row-indexed color curve texture.
inline constexpr TCHAR CurveAtlasClass[] = TEXT("CurveLinearColorAtlas");

/// UE 5.6 ImageCore RGBA16F ordinal for linear lookup textures.
inline constexpr uint8 RGBA16FFormat = 4;
/// UE 5.6 ImageCore RGBA32F ordinal for full precision lookups.
inline constexpr uint8 RGBA32FFormat = 5;

/// UE 5.6 ImageCore BGRA8 ordinal used by the portable wire format.
inline constexpr uint8 BGRA8Format = 1;

/** @brief Checks the pixel layout required by high-quality slots.
 * @param Desc Raw mip description decoded or prepared by the SDK.
 * @return True for GPU color planes stored as linear or sRGB BGRA8.
 * @details RGB omits alpha when compressing. RGBA retains it.
 */
inline bool IsHighQualityColor(const FDescription& Desc)
{
	return Desc.Format == BGRA8Format && (Desc.Usage == EUsage::RGB || Desc.Usage == EUsage::RGBA) &&
	       (Desc.Gamma == static_cast<uint8>(EGammaSpace::Linear) ||
	        Desc.Gamma == static_cast<uint8>(EGammaSpace::sRGB));
}

/** @brief Checks whether the pyramid can have a streamed mip prefix.
 * @param Desc Portable texture metadata before target mip limits.
 * @return True for a physical GPU pyramid with at least two candidate
 * levels and a supported streaming layout.
 */
inline bool IsStreamable(const FDescription& Desc)
{
	return Desc.HasValidDimensions() && Desc.Usage < EUsage::CPU && !Desc.TileSize && Desc.Levels >= 2 &&
	       Desc.Layout().CanStream();
}
} // namespace ModContent::Texture
