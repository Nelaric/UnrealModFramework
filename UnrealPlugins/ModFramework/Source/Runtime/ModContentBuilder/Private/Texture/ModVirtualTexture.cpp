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

/** @brief Prevalidated physical dimensions and the square padded Morton
 * address range.
 */
struct FGrid
{
	uint32 Width;
	uint32 Height;
	uint32 End;
};

FGrid GridFor(const FMipView& Top, int32 TileSize, int32 Level)
{
	// Halve the virtual grid with upward rounding at each level.
	// An odd surface can still need a final tile after its source
	// pixels have rounded down to an exact tile multiple.
	const int32 Span = TileSize << Level;
	const uint32 Width = FMath::DivideAndRoundUp(Top.Width, Span);
	const uint32 Height = FMath::DivideAndRoundUp(Top.Height, Span);
	const uint32 Edge = FMath::RoundUpToPowerOfTwo(FMath::Max(Width, Height));
	return {Width, Height, Edge * Edge};
}

int32 PageBytes(const FDescription& Desc, EPixelFormat Format)
{
	const int32 Edge = Desc.TileSize + Desc.Border * 2;
	return static_cast<int32>(EncodedSize(Format, {Edge, Edge, 1, {}}));
}

void WriteGrid(FArchive& Ar, FGrid Grid, bool bPopulated)
{
	TArray<uint32> Starts;
	TArray<uint32> Offsets;
	if (!bPopulated)
	{
		// The virtual address space continues after the source block
		// runs out of physical mips along its shorter axis.
		Starts.Add(0);
		Offsets.Add(MAX_uint32);
		Ar << Grid.Width << Grid.Height << Grid.End << Starts << Offsets;
		return;
	}
	uint32 Pages = 0;
	bool bInBounds = false;
	for (uint32 Id = 0; Id < Grid.End; ++Id)
	{
		const bool bExists =
		    FMath::ReverseMortonCode2(Id) < Grid.Width && FMath::ReverseMortonCode2(Id >> 1) < Grid.Height;
		if (bExists != bInBounds)
		{
			Starts.Add(Id);
			Offsets.Add(bExists ? Pages : MAX_uint32);
			bInBounds = bExists;
		}
		Pages += bExists;
	}
	Ar << Grid.Width << Grid.Height << Grid.End << Starts << Offsets;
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
	const int32 OriginX = X * Desc.TileSize - Desc.Border;
	const int32 OriginY = Y * Desc.TileSize - Desc.Border;
	for (int32 Row = 0; Row < Edge; ++Row)
	{
		const int32 V = Resolve(OriginY + Row, Mip.Height, Desc.AddressY);
		const uint8* RowStart = Mip.Bytes.GetData() + V * Mip.Width * Stride;
		uint8* Target = Tile.GetData() + Row * Edge * Stride;
		if (OriginX >= 0 && OriginX + Edge <= Mip.Width)
		{
			FMemory::Memcpy(Target, RowStart + OriginX * Stride, Edge * Stride);
			continue;
		}
		for (int32 Col = 0; Col < Edge; ++Col)
		{
			const int32 U = Resolve(OriginX + Col, Mip.Width, Desc.AddressX);
			FMemory::Memcpy(Target + Col * Stride, RowStart + U * Stride, Stride);
		}
	}
}

void WriteDirectory(FArchive& Ar, const FDescription& Desc, TConstArrayView<FMipView> Levels, uint32 TileBytes,
                    const FVirtualTextureSize& Size, TArray<uint32>& ChunkSizes)
{
	bool bCooked = true;
	uint32 One = 1;
	uint32 TileSize = Desc.TileSize;
	uint32 Border = Desc.Border;
	uint32 Count = Levels.Num();
	uint32 Width = Levels[0].Width;
	uint32 Height = Levels[0].Height;
	TArray<uint32> LayerOffsets{TileBytes};
	TArray<uint32> ChunkIndices;
	TArray<uint32> ChunkBases;
	ChunkSizes.Init(ChunkHeaderBytes, Size.Chunks);
	for (int32 Level = 0; Level < Levels.Num(); ++Level)
	{
		const int32 Chunk = FMath::Min(Level, Size.Chunks - 1);
		ChunkIndices.Add(Chunk);
		if (Level < Size.TiledLevels)
		{
			const FGrid Grid = GridFor(Levels[0], Desc.TileSize, Level);
			ChunkBases.Add(ChunkSizes[Chunk]);
			ChunkSizes[Chunk] += TileBytes * Grid.Width * Grid.Height;
		}
		else
		{
			ChunkBases.Add(MAX_uint32);
		}
	}
	Ar << bCooked << One << One << One << TileSize << Border << LayerOffsets;
	Ar << Count << Width << Height << ChunkIndices << ChunkBases << Count;
	for (int32 Level = 0; Level < Levels.Num(); ++Level)
	{
		WriteGrid(Ar, GridFor(Levels[0], Desc.TileSize, Level), Level < Size.TiledLevels);
	}
	// The explicit per-tile offset arrays are empty for fixed-size hardware blocks.
	int32 Empty = 0;
	Ar << Empty << Empty << Empty;
}

bool WritePages(FArchive& Ar, const FDescription& Desc, const FMipView& Level, FGrid Grid, EPixelFormat Format,
                bool bDxt5Normals)
{
	const int32 Edge = Desc.TileSize + Desc.Border * 2;
	const int32 Stride =
	    static_cast<int32>(ERawImageFormat::GetBytesPerPixel(static_cast<ERawImageFormat::Type>(Desc.Format)));
	TArray<uint8> Tile;
	Tile.SetNumUninitialized(Edge * Edge * Stride);
	for (uint32 Id = 0; Id < Grid.End; ++Id)
	{
		const uint32 X = FMath::ReverseMortonCode2(Id);
		const uint32 Y = FMath::ReverseMortonCode2(Id >> 1);
		if (X < Grid.Width && Y < Grid.Height)
		{
			CopyPage(Tile, Level, Desc, X, Y, Stride);
			WritePixels(Ar, {Edge, Edge, 1, Tile}, Format, Desc, bDxt5Normals);
		}
	}
	return !Ar.IsError();
}

bool WriteChunk(FArchive& Ar, FResourceArtifact& Artifact, const FDescription& Desc, TConstArrayView<FMipView> Levels,
                int32 First, int32 EndLevel, uint32 Total, EPixelFormat Format, bool bDxt5Normals)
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
			const FGrid Grid = GridFor(Levels[0], Desc.TileSize, Level);
			if (!WritePages(Bulk, Desc, Levels[Level], Grid, Format, bDxt5Normals))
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

FVirtualTextureSize VirtualTextureBound(const FDescription& Desc, TConstArrayView<FMipView> Levels, EPixelFormat Format)
{
	const int32 TileBytes = VirtualPages::PageBytes(Desc, Format);
	FVirtualTextureSize Size;
	const uint32 ShortEdge = FMath::Min(Levels[0].Width, Levels[0].Height);
	Size.TiledLevels = FMath::Min(Levels.Num(), 1 + static_cast<int32>(FMath::CeilLogTwo(ShortEdge)));
	// UE 5.6 collects the remaining levels into one chunk when a
	// resolution first falls below the area of a 1024-square image.
	const uint32 Span = FMath::DivideAndRoundUp(1024, int32(Desc.TileSize));
	bool bTail = false;
	for (int32 Level = 0; Level < Levels.Num(); ++Level)
	{
		const auto Grid = VirtualPages::GridFor(Levels[0], Desc.TileSize, Level);
		// Each occupied run can be followed by at most one empty run.
		// A run holds a Morton start address and an offset into the pages.
		const uint32 Runs = FMath::Min(Grid.End, 2u * Grid.Width * Grid.Height);
		Size.Metadata += 256 + int64(Runs) * 8;
		if (Level < Size.TiledLevels)
		{
			const uint32 Tiles = Grid.Width * Grid.Height;
			if (!bTail)
			{
				Size.Bulk += VirtualPages::ChunkHeaderBytes;
				++Size.Chunks;
				bTail = Tiles < Span * Span;
			}
			Size.Bulk += int64(TileBytes) * Tiles;
		}
	}
	return Size;
}

bool WriteVirtualTexture(FArchive& Output, FResourceArtifact& Artifact, const FDescription& Desc,
                         TConstArrayView<FMipView> Levels, EPixelFormat Format, bool bDxt5Normals)
{
	// The shortest edge determines the last populated level. A
	// rectangular texture can still have several pixels on that level.
	const FVirtualTextureSize Size = VirtualTextureBound(Desc, Levels, Format);
	const FMipView& LastPage = Levels[Size.TiledLevels - 1];
	const auto Raw = static_cast<ERawImageFormat::Type>(Desc.Format);
	if (FMath::Min(LastPage.Width, LastPage.Height) != 1 || LastPage.Planes != 1)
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
	TArray<uint32> ChunkSizes;
	VirtualPages::WriteDirectory(Output, Desc, Levels, VirtualPages::PageBytes(Desc, Format), Size, ChunkSizes);
	FString Name(GetPixelFormatString(Format));
	int32 Count = ChunkSizes.Num();
	Output << Name << Fallback << Count;
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const int32 EndLevel = Index + 1 == Count ? Size.TiledLevels : Index + 1;
		if (!VirtualPages::WriteChunk(Output, Artifact, Desc, Levels, Index, EndLevel, ChunkSizes[Index], Format,
		                              bDxt5Normals))
		{
			return false;
		}
	}
	return true;
}
} // namespace ModContent::Texture
