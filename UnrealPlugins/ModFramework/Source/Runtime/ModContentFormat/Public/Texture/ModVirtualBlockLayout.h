// Copyright (c) 2026 Nelaric Contributors
/** @file ModVirtualBlockLayout.h
 * @brief Defines the placement and sampling ranges of virtual texture blocks.
 */
#pragma once

#include "CoreMinimal.h"

/// Block geometry shared by the author, admission and texture builder.
namespace ModContent::Texture
{
/// Largest portable edge of one source image, before device limits.
inline constexpr int32 MaxEdge = 16384;
/// UE 5.6 addresses at most 4096 tiles on each virtual page table axis.
inline constexpr int32 MaxVirtualTiles = 1 << 12;
/// Bound the number of source records independently of canvas dimensions.
inline constexpr int32 MaxVirtualBlocks = 4096;

/// One occupied UDIM cell. The first entry is the source's primary block.
struct FVirtualBlock
{
	/// Horizontal block coordinate in the imported grid.
	uint16 X = 0;
	/// Vertical coordinate before UE's UV transformation.
	uint16 Y = 0;
	/// First canvas level at which this source has pixels.
	uint8 Bias = 0;
	/// Index of the first plane, derived from preceding block sizes.
	int32 FirstView = 0;
};

/** @brief Describes a sparse texture without a full-resolution atlas.
 * @details Each source contributes independent mips down to a common
 * tile-sized level. Subsequent mips use a shared, padded image. Block
 * zero also retains its complete ordinary chain for non-VT platforms.
 */
struct FVirtualBlockLayout
{
	/// Occupied cells, in source order. Empty for a single image.
	TArray<FVirtualBlock> Cells;
	/// Authored cap on dimensions used for the logical LOD calculation.
	int32 MaxSize = 0;
	/// Width of a separate primary chain when VT needs an enlarged cell.
	uint16 PrimaryWidth = 0;
	/// Height of the unscaled primary chain, if present.
	uint16 PrimaryHeight = 0;
	/// Zero when the first virtual block already has its ordinary mips.
	uint8 PrimaryLevels = 0;
	/// Width in blocks of the logical texture, including gaps.
	int32 Columns = 1;
	/// Height in blocks of the logical texture, including gaps.
	int32 Rows = 1;
	/// Last mip for which each cell has its own pixels.
	int32 Join = 0;
	/// Mip count for the logical canvas, down to the last texel.
	int32 Levels = 0;
	/// Plane index of the first mip shared by all blocks.
	int32 TailView = 0;
	/// Width of the padded image used to generate the shared mips.
	int32 TailWidth = 0;
	/// Height of the padded image used to generate the shared mips.
	int32 TailHeight = 0;

	/** @brief Resolves the vertical block location used by UE's UVs.
	 * @param Cell Validated source block.
	 * @return Wrapped vertical coordinate after the import transform.
	 */
	int32 Row(const FVirtualBlock& Cell) const
	{
		return (Rows - Cell.Y) % Rows;
	}

	/** @brief Derives all offsets and dimensions from the source cells.
	 * @param Width Largest block width.
	 * @param Height Largest block height.
	 * @param Tile Tile edge excluding the border.
	 * @return False on duplicate cells, invalid biases or excessive bounds.
	 */
	bool Resolve(int32 Width, int32 Height, int32 Tile)
	{
		if (Cells.Num() < 2 || Cells.Num() > MaxVirtualBlocks || MaxSize < 0 || Tile < 16 || Tile > 1024 ||
		    Width < Tile || Height < Tile || Width > MaxEdge || Height > MaxEdge ||
		    !FMath::IsPowerOfTwo(uint32(Tile)) || !FMath::IsPowerOfTwo(uint32(Width)) ||
		    !FMath::IsPowerOfTwo(uint32(Height)))
		{
			return false;
		}
		if (PrimaryLevels)
		{
			if (!PrimaryWidth || !PrimaryHeight || PrimaryWidth > MaxEdge || PrimaryHeight > MaxEdge ||
			    PrimaryLevels > 1 + FMath::FloorLog2(uint32(FMath::Max(PrimaryWidth, PrimaryHeight))))
			{
				return false;
			}
		}
		else if (PrimaryWidth || PrimaryHeight)
		{
			return false;
		}
		Join = int32(FMath::FloorLog2(uint32(FMath::Min(Width, Height) / Tile)));
		const int32 BlockLevels = 1 + int32(FMath::FloorLog2(uint32(FMath::Max(Width, Height))));
		Columns = Rows = 1;
		TailView = PrimaryLevels;
		bool bFullSize = false;
		TSet<uint32> Seen;
		for (int32 Index = 0; Index < Cells.Num(); ++Index)
		{
			auto& Cell = Cells[Index];
			const uint32 Key = (uint32(Cell.Y) << 16) | Cell.X;
			if (Cell.Bias > Join || Seen.Contains(Key))
			{
				return false;
			}
			Seen.Add(Key);
			bFullSize |= Cell.Bias == 0;
			Columns = FMath::Max(Columns, int32(Cell.X) + 1);
			Rows = FMath::Max(Rows, int32(Cell.Y) + 1);
			Cell.FirstView = TailView;
			TailView += ((Index || PrimaryLevels) ? Join + 1 : BlockLevels) - Cell.Bias;
		}
		if (!bFullSize || Columns > MaxVirtualTiles / (Width / Tile) || Rows > MaxVirtualTiles / (Height / Tile))
		{
			return false;
		}
		const int32 FullWidth = Columns * Width;
		const int32 FullHeight = Rows * Height;
		Levels = 1 + int32(FMath::FloorLog2(uint32(FMath::Max(FullWidth, FullHeight))));
		TailWidth = int32(FMath::RoundUpToPowerOfTwo(uint32(FullWidth >> Join)));
		TailHeight = int32(FMath::RoundUpToPowerOfTwo(uint32(FullHeight >> Join)));
		return TailWidth <= MaxEdge && TailHeight <= MaxEdge && PrimaryWidth <= (Width >> Cells[0].Bias) &&
		       PrimaryHeight <= (Height >> Cells[0].Bias);
	}

	/** @brief Transfers source placement and resolution settings.
	 * @param Ar Texture slot reader or writer.
	 * @param Width Largest block width.
	 * @param Height Largest block height.
	 * @param Tile Tile edge excluding the border.
	 * @return True for one ordinary image or a valid block layout.
	 */
	bool Serialize(FArchive& Ar, int32 Width, int32 Height, int32 Tile)
	{
		int32 Count = Cells.Num();
		Ar << Count;
		if (Ar.IsError() || Count < 0 || Count == 1 || Count > MaxVirtualBlocks ||
		    (Ar.IsLoading() && Count && int64(Count) * 5 + 9 > Ar.TotalSize() - Ar.Tell()))
		{
			return false;
		}
		if (Count)
		{
			Ar << MaxSize << PrimaryWidth << PrimaryHeight << PrimaryLevels;
		}
		if (Ar.IsLoading())
		{
			Cells.SetNum(Count);
		}
		for (auto& Cell : Cells)
		{
			Ar << Cell.X << Cell.Y << Cell.Bias;
		}
		return !Ar.IsError() && (!Count || Resolve(Width, Height, Tile));
	}
};
} // namespace ModContent::Texture
