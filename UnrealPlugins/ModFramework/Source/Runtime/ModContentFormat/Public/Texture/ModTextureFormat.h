// Copyright (c) 2026 Nelaric Contributors
/** @file ModTextureFormat.h
 * @brief Describes the raw mip stream shared by the portable texture
 * compiler and native texture builder.
 * @details The slot contains a bounded description followed by tightly
 * packed mip planes, largest first.
 * No RHI, platform tiling, bulk addresses or compression formats are
 * embedded in this stream.
 */
#pragma once

#include "CoreMinimal.h"
#include "ModTextureMipLayout.h"

/// Platform-independent texture inputs for the Texture resource slot.
namespace ModContent::Texture
{
/// Original complete pyramid with resident mip or virtual tile storage.
inline constexpr uint32 ResidentVersion = 1;

/// Ordinary 2D mips that the target may stream.
inline constexpr uint32 StreamableVersion = 2;

/// High-quality color request for resident mips or virtual tiles.
inline constexpr uint32 HighQualityVersion = 3;

/// High-quality color request for a streamable 2D pyramid.
inline constexpr uint32 HighQualityStreamableVersion = 4;

/// Mip pyramid with signed asset bias and device group selection.
inline constexpr uint32 ProfileVersion = 5;

/// Device-selected mip streaming for 2D arrays and volume textures.
inline constexpr uint32 LayeredStreamableVersion = 6;

/** @brief Identifies resource headers with device group settings.
 * @param SlotVersion Texture resource revision.
 * @return True when the group name and mip options are present.
 */
inline constexpr bool HasProfile(uint32 SlotVersion)
{
	return SlotVersion == ProfileVersion || SlotVersion == LayeredStreamableVersion;
}

/** @brief Checks the version before decoding the mip layout.
 * @param SlotVersion Texture resource revision from the archive.
 * @return True for revisions using the shared raw mip protocol.
 */
inline constexpr bool IsSupportedVersion(uint32 SlotVersion)
{
	return SlotVersion == ResidentVersion || SlotVersion == StreamableVersion || SlotVersion == HighQualityVersion ||
	       SlotVersion == HighQualityStreamableVersion || HasProfile(SlotVersion);
}

/** @brief Identifies ordinary mip chains eligible for streaming.
 * @param SlotVersion Texture resource revision from the archive.
 * @return True when streaming was allowed by the author asset.
 */
inline constexpr bool IsStreamableVersion(uint32 SlotVersion)
{
	return SlotVersion == StreamableVersion || SlotVersion == HighQualityStreamableVersion ||
	       SlotVersion == LayeredStreamableVersion;
}

/** @brief Identifies high-quality color compression requests.
 * @param SlotVersion Texture resource revision from the archive.
 * @return True when the target should prefer a higher precision codec.
 */
inline constexpr bool IsHighQualityVersion(uint32 SlotVersion)
{
	return SlotVersion == HighQualityVersion || SlotVersion == HighQualityStreamableVersion;
}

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
	/// Signed bias with a device group, otherwise the number of mips to strip.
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

	/// Device profile group name. Empty for versions 1 through 4.
	FString Group;
	/// The asset permits streaming when supported by its target.
	bool bStreamable = false;
	/// Use a high precision color codec when available.
	bool bHighQuality = false;
	/// Respect the device group's choice to disable mip generation.
	bool bInheritMips = false;
	/// Inherit the group's load policy instead of an explicit asset override.
	bool bInheritLoad = false;

	/** @brief Transfers the native-independent mip header.
	 * @param Ar Little-endian archive supplied by the compiler or builder.
	 * @param SlotVersion Texture revision from the resource slot.
	 * @validation Rejects unknown flags and invalid group identifiers.
	 */
	void Serialize(FArchive& Ar, uint32 SlotVersion)
	{
		Ar << Width << Height << Slices << Levels << LodBias << Shape << Usage << Format << Gamma;
		Ar << TileSize << Border << AddressX << AddressY;
		if (!HasProfile(SlotVersion))
		{
			bStreamable = IsStreamableVersion(SlotVersion);
			bHighQuality = IsHighQualityVersion(SlotVersion);
			if (!IsSupportedVersion(SlotVersion) || LodBias < 0 || LodBias >= Levels ||
			    (bStreamable && Shape != EShape::Plane))
			{
				Ar.SetError();
			}
			return;
		}

		// Texture groups are engine enum identifiers, never display names.
		// Bound the name before reading any bytes or interning a symbol.
		ANSICHAR Name[64]{};
		if (Ar.IsSaving() && Group.Len() > static_cast<int32>(UE_ARRAY_COUNT(Name)))
		{
			Ar.SetError();
			return;
		}
		uint8 Length = static_cast<uint8>(Group.Len());
		uint8 Options =
		    (bStreamable ? 1 : 0) | (bHighQuality ? 2 : 0) | (bInheritMips ? 4 : 0) | (bInheritLoad ? 8 : 0);
		Ar << Options << Length;
		if (Ar.IsError() || Options > 15 || !Length || Length > UE_ARRAY_COUNT(Name) || Levels < 2 ||
		    Usage == EUsage::CPU)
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
		}
		// Keep legacy streaming revisions restricted to ordinary 2D images.
		const bool bLayered = SlotVersion == LayeredStreamableVersion;
		if ((bLayered ? !bStreamable || !Layout().IsLayered() : bStreamable && Shape != EShape::Plane) ||
		    !Group.StartsWith(TEXT("TEXTUREGROUP_"), ESearchCase::CaseSensitive) || Group == TEXT("TEXTUREGROUP_MAX"))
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
		    Levels < 1 || Levels > MaxLevels || (Group.IsEmpty() && (LodBias < 0 || LodBias >= Levels)))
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
	return Desc.HasValidDimensions() && Desc.Usage < EUsage::CPU && !Desc.TileSize &&
	       (Desc.Group.IsEmpty() ? Desc.Levels - Desc.LodBias : Desc.Levels) >= 2 && Desc.Layout().CanStream();
}
} // namespace ModContent::Texture
