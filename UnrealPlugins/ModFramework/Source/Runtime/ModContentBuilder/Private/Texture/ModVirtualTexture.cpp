// Copyright (c) 2026 Nelaric Contributors
/** @file ModVirtualTexture.cpp
 * @brief Builds single-layer virtual texture chunks using Morton-ordered GPU
 * tiles.
 * @details Large mips are independently readable. Small mips share a chunk.
 * Compact run tables exclude unused Morton addresses in rectangular
 * grids without allocating a padded texture.
 */
#include "ModVirtualTexture.h"

#include "Engine/TextureDefines.h"
#include "ImageCore.h"
#include "Misc/SecureHash.h"
#include "ModExternalBulk.h"

namespace ModContent::Texture
{
namespace VirtualPages
{
constexpr uint32 ChunkHeaderBytes = 4;

// Block boundaries align with whole pages until the shared mip tail.
// Generate only occupied rectangles so holes cost no tile storage.
bool PlacePages(const FDescription& Desc, int32 Level, int32 MaxPages, FVirtualGrid& Grid)
{
	const auto& Layout = Desc.Blocks;
	if (Layout.Cells.IsEmpty() || Level > Layout.Join)
	{
		const int32 View = Layout.Cells.IsEmpty() ? Level : Layout.TailView + Level - Layout.Join - 1;
		if (Grid.Width * Grid.Height > uint32(MaxPages))
		{
			return false;
		}
		Grid.Pages.Reserve(Grid.Width * Grid.Height);
		for (uint32 Id = 0; Id < Grid.End; ++Id)
		{
			if (FMath::ReverseMortonCode2(Id) < Grid.Width && FMath::ReverseMortonCode2(Id >> 1) < Grid.Height)
			{
				Grid.Pages.Add({Id, View});
			}
		}
		return true;
	}

	const uint32 Across = Grid.Width / Layout.Columns;
	const uint32 Down = Grid.Height / Layout.Rows;
	for (const auto& Cell : Layout.Cells)
	{
		if (Level < Cell.Bias)
		{
			continue;
		}
		if (Across * Down > uint32(MaxPages - Grid.Pages.Num()))
		{
			return false;
		}
		const int32 View = Cell.FirstView + Level - Cell.Bias;
		const uint32 Left = Cell.X * Across;
		const uint32 Top = Layout.Row(Cell) * Down;
		for (uint32 Y = 0; Y < Down; ++Y)
		{
			const uint32 Row = FMath::MortonCode2(Top + Y) << 1;
			for (uint32 X = 0; X < Across; ++X)
			{
				Grid.Pages.Add({Row | FMath::MortonCode2(Left + X), View});
			}
		}
	}
	Grid.Pages.Sort([](const FVirtualPage& A, const FVirtualPage& B) { return A.Address < B.Address; });
	return !Grid.Pages.IsEmpty();
}

int32 PageBytes(const FDescription& Desc, EPixelFormat Format)
{
	const int32 Edge = Desc.TileSize + Desc.Border * 2;
	return static_cast<int32>(EncodedSize(Format, {Edge, Edge, 1, {}}));
}

// A run maps consecutive Morton addresses onto consecutive tile payloads.
// Include the empty prefix when the first source cell does not start at zero.
void WriteGrid(FArchive& Ar, const FVirtualGrid& Grid)
{
	TArray<uint32> Starts;
	TArray<uint32> Offsets;
	uint32 Next = 0;
	for (int32 Index = 0; Index < Grid.Pages.Num(); ++Index)
	{
		const uint32 Address = Grid.Pages[Index].Address;
		if (Address > Next)
		{
			Starts.Add(Next);
			Offsets.Add(MAX_uint32);
		}
		if (!Index || Address > Next)
		{
			Starts.Add(Address);
			Offsets.Add(Index);
		}
		Next = Address + 1;
	}
	if (Next < Grid.End)
	{
		Starts.Add(Next);
		Offsets.Add(MAX_uint32);
	}
	uint32 Width = Grid.Width, Height = Grid.Height, End = Grid.End;
	Ar << Width << Height << End << Starts << Offsets;
}

int32 Resolve(int32 Position, int32 Size, uint8 Address)
{
	if (Address == TA_Clamp)
	{
		return FMath::Clamp(Position, 0, Size - 1);
	}
	const int32 Period = Address == TA_Wrap ? Size : 2 * Size;
	const int32 Index = (Position % Period + Period) % Period;
	return Index < Size ? Index : Period - Index - 1;
}

void CopyPage(TArray<uint8>& Tile, const FMipView& Mip, const FDescription& Desc, int32 X, int32 Y, int32 Stride)
{
	const int32 Edge = Desc.TileSize + 2 * Desc.Border;
	// Imported UVs can select a different cell outside the [0,1) range.
	// A physical tile border must never wrap to the other side of its block.
	const uint8 AddressX = Desc.Blocks.Cells.IsEmpty() ? Desc.AddressX : uint8(TA_Clamp);
	const uint8 AddressY = Desc.Blocks.Cells.IsEmpty() ? Desc.AddressY : uint8(TA_Clamp);
	const int32 OriginX = X * Desc.TileSize - Desc.Border;
	const int32 OriginY = Y * Desc.TileSize - Desc.Border;
	for (int32 Row = 0; Row < Edge; ++Row)
	{
		const int32 V = Resolve(OriginY + Row, Mip.Height, AddressY);
		const uint8* RowStart = Mip.Bytes.GetData() + V * Mip.Width * Stride;
		uint8* Target = Tile.GetData() + Row * Edge * Stride;
		if (OriginX >= 0 && OriginX + Edge <= Mip.Width)
		{
			FMemory::Memcpy(Target, RowStart + OriginX * Stride, Edge * Stride);
			continue;
		}
		for (int32 Col = 0; Col < Edge; ++Col)
		{
			const int32 U = Resolve(OriginX + Col, Mip.Width, AddressX);
			FMemory::Memcpy(Target + Col * Stride, RowStart + U * Stride, Stride);
		}
	}
}

void WriteDirectory(FArchive& Ar, const FDescription& Desc, uint32 TileBytes, const FVirtualTexturePlan& Plan)
{
	bool bCooked = true;
	uint32 Layers = 1, Columns = Desc.Blocks.Columns, Rows = Desc.Blocks.Rows;
	uint32 TileSize = Desc.TileSize, Border = Desc.Border;
	uint32 Count = Plan.Grids.Num();
	uint32 Width = Plan.Width, Height = Plan.Height;
	TArray<uint32> LayerOffsets{TileBytes};
	TArray<uint32> ChunkIndices;
	TArray<uint32> ChunkBases = Plan.ChunkBases;
	for (int32 Level = 0; Level < Plan.Grids.Num(); ++Level)
	{
		ChunkIndices.Add(FMath::Min(Level, Plan.ChunkSizes.Num() - 1));
	}
	Ar << bCooked << Layers << Columns << Rows << TileSize << Border << LayerOffsets;
	Ar << Count << Width << Height << ChunkIndices << ChunkBases << Count;
	for (const auto& Grid : Plan.Grids)
	{
		WriteGrid(Ar, Grid);
	}
	// The explicit per-tile offset arrays are empty for fixed-size hardware blocks.
	int32 Empty = 0;
	Ar << Empty << Empty << Empty;
}

bool WritePages(FArchive& Ar, const FDescription& Desc, TConstArrayView<FMipView> Levels, const FVirtualGrid& Grid,
                EPixelFormat Format, bool bDxt5Normals)
{
	const int32 Edge = Desc.TileSize + Desc.Border * 2;
	const int32 Stride =
	    static_cast<int32>(ERawImageFormat::GetBytesPerPixel(static_cast<ERawImageFormat::Type>(Desc.Format)));
	TArray<uint8> Tile;
	Tile.SetNumUninitialized(Edge * Edge * Stride);
	for (const auto& Page : Grid.Pages)
	{
		const FMipView& Mip = Levels[Page.View];
		const uint32 X = FMath::ReverseMortonCode2(Page.Address);
		const uint32 Y = FMath::ReverseMortonCode2(Page.Address >> 1);
		// Recover the coordinate within this cell. Tail views already span
		// the entire canvas, including any padding used by the mip filter.
		const uint32 Across = FMath::DivideAndRoundUp(Mip.Width, int32(Desc.TileSize));
		const uint32 Down = FMath::DivideAndRoundUp(Mip.Height, int32(Desc.TileSize));
		CopyPage(Tile, Mip, Desc, X % Across, Y % Down, Stride);
		WritePixels(Ar, {Edge, Edge, 1, Tile}, Format, Desc, bDxt5Normals);
	}
	return !Ar.IsError();
}

bool WriteChunk(FArchive& Ar, FResourceArtifact& Artifact, const FDescription& Desc, TConstArrayView<FMipView> Levels,
                const FVirtualTexturePlan& Plan, int32 First, int32 EndLevel, uint32 Total, EPixelFormat Format,
                bool bDxt5Normals)
{
	// A raw GPU chunk has a reserved word and no codec payload.
	// Page offsets in the directory are relative to this word.
	uint32 FirstPage = ChunkHeaderBytes;
	uint8 RawGpu = 4;
	FSHAHash Hash{};
	const int64 HashPosition = Ar.Tell();
	Ar << Hash << Total << FirstPage << RawGpu << FirstPage;

	const int32 Start = Artifact.Bulk.Num();
	auto WriteData = [&](FArchive& Bulk)
	{
		uint32 Header = 0;
		Bulk << Header;
		for (int32 Level = First; Level < EndLevel; ++Level)
		{
			if (!Plan.Grids[Level].Pages.IsEmpty() &&
			    !WritePages(Bulk, Desc, Levels, Plan.Grids[Level], Format, bDxt5Normals))
			{
				return false;
			}
		}
		return true;
	};
	if (!WriteExternalBulk(Ar, Artifact, static_cast<int32>(Total), WriteData))
	{
		return false;
	}

	// The digest covers the complete chunk including its reserved word.
	// Only the compact descriptor contributes to the export skip length.
	FSHA1::HashBuffer(Artifact.Bulk.GetData() + Start, Total, Hash.Hash);
	const int64 End = Ar.Tell();
	Ar.Seek(HashPosition);
	Ar << Hash;
	Ar.Seek(End);
	return !Ar.IsError();
}
} // namespace VirtualPages

bool PlanVirtualTexture(const FDescription& Desc, TConstArrayView<FMipView> Levels, int32 First, EPixelFormat Format,
                        FVirtualTexturePlan& Plan)
{
	const auto& Layout = Desc.Blocks;
	const bool bBlocked = !Layout.Cells.IsEmpty();
	const int32 Count = bBlocked ? Layout.Levels : Desc.Levels;
	if (First < 0 || First >= Count)
	{
		return false;
	}
	Plan.Width = FMath::Max(1, (Desc.Width * Layout.Columns) >> First);
	Plan.Height = FMath::Max(1, (Desc.Height * Layout.Rows) >> First);
	const int32 TileBytes = VirtualPages::PageBytes(Desc, Format);
	if (TileBytes <= 0)
	{
		return false;
	}
	// An ordinary rectangular image stops providing pages when its
	// shorter edge ends. A UDIM has a combined tail down to the last mip.
	const uint32 ShortEdge = FMath::Min(Desc.Width, Desc.Height);
	const int32 Last = bBlocked ? Count - 1 : FMath::Min(Count - 1, int32(FMath::CeilLogTwo(ShortEdge)));
	if (First > Last)
	{
		return false;
	}
	const uint32 Span = FMath::DivideAndRoundUp(1024, int32(Desc.TileSize));
	bool bTail = false;
	for (int32 Level = First; Level < Count; ++Level)
	{
		auto& Grid = Plan.Grids.AddDefaulted_GetRef();
		const uint32 Scale = 1u << (Level - First);
		Grid.Width = FMath::DivideAndRoundUp(FMath::DivideAndRoundUp(Plan.Width, uint32(Desc.TileSize)), Scale);
		Grid.Height = FMath::DivideAndRoundUp(FMath::DivideAndRoundUp(Plan.Height, uint32(Desc.TileSize)), Scale);
		const uint32 Edge = FMath::RoundUpToPowerOfTwo(FMath::Max(Grid.Width, Grid.Height));
		Grid.End = Edge * Edge;
		if (Level > Last)
		{
			// Empty levels retain a complete directory entry.
			Plan.ChunkBases.Add(MAX_uint32);
			Plan.Metadata += 256;
			continue;
		}
		if (!bTail)
		{
			Plan.Bulk += VirtualPages::ChunkHeaderBytes;
			Plan.ChunkSizes.Add(VirtualPages::ChunkHeaderBytes);
		}
		if (Plan.Bulk >= MaxSectionSize ||
		    !VirtualPages::PlacePages(Desc, Level, int32((MaxSectionSize - Plan.Bulk) / TileBytes), Grid))
		{
			return false;
		}
		const uint32 Tiles = Grid.Pages.Num();
		const uint32 Bytes = Tiles * TileBytes;
		Plan.ChunkBases.Add(Plan.ChunkSizes.Last());
		Plan.ChunkSizes.Last() += Bytes;
		Plan.Bulk += Bytes;
		Plan.Metadata += 256 + int64(FMath::Min(Grid.End, 2u * Tiles + 1u)) * 8;
		bTail |= Tiles < Span * Span;
		Plan.FallbackView = Grid.Pages.Last().View;
	}
	return Levels.IsValidIndex(Plan.FallbackView);
}

bool WriteVirtualTexture(FArchive& Output, FResourceArtifact& Artifact, const FDescription& Desc,
                         TConstArrayView<FMipView> Levels, const FVirtualTexturePlan& Plan, EPixelFormat Format,
                         bool bDxt5Normals)
{
	const FMipView& LastPage = Levels[Plan.FallbackView];
	const auto Raw = static_cast<ERawImageFormat::Type>(Desc.Format);
	if (LastPage.Planes != 1)
	{
		return false;
	}
	// The portable byte stream can be unaligned for half and float
	// formats. Keep the conversion in aligned ImageCore storage.
	FImage Source(LastPage.Width, LastPage.Height, Raw, static_cast<EGammaSpace>(Desc.Gamma));
	if (Source.RawData.Num() != LastPage.Bytes.Num())
	{
		return false;
	}
	FMemory::Memcpy(Source.RawData.GetData(), LastPage.Bytes.GetData(), LastPage.Bytes.Num());
	FImage Sample;
	FImageCore::ResizeImageAllocDest(Source, Sample, 1, 1, ERawImageFormat::RGBA32F, EGammaSpace::Linear);
	FLinearColor Fallback = Sample.AsRGBA32F()[0];
	if (!FMath::IsFinite(Fallback.R) || !FMath::IsFinite(Fallback.G) || !FMath::IsFinite(Fallback.B) ||
	    !FMath::IsFinite(Fallback.A))
	{
		return false;
	}

	if (Desc.Usage == EUsage::Normal && Format != PF_BC5)
	{
		Fallback.A = bDxt5Normals ? Fallback.R : Fallback.G;
	}
	else if (Desc.Usage == EUsage::RGB && GPixelFormats[Format].BlockSizeX == 4)
	{
		// Compressed RGB tiles sample as opaque, including a source
		// whose alpha was discarded by the texture's build settings.
		Fallback.A = 1.0f;
	}
	VirtualPages::WriteDirectory(Output, Desc, VirtualPages::PageBytes(Desc, Format), Plan);
	FString Name(GetPixelFormatString(Format));
	int32 Count = Plan.ChunkSizes.Num();
	Output << Name << Fallback << Count;
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const int32 EndLevel = Index + 1 == Count ? Plan.Grids.Num() : Index + 1;
		if (!VirtualPages::WriteChunk(Output, Artifact, Desc, Levels, Plan, Index, EndLevel, Plan.ChunkSizes[Index],
		                              Format, bDxt5Normals))
		{
			return false;
		}
	}
	return true;
}
} // namespace ModContent::Texture
