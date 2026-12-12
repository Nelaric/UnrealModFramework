// Copyright (c) 2026 Nelaric Contributors
/** @file ModVirtualTexture.cpp
 * @brief Builds single-layer virtual texture chunks using Morton-ordered GPU
 * tiles.
 * @details Each mip is independently readable through its bulk handle.
 * Compact run tables exclude
 * the unused portions of rectangular Morton grids without allocating a
 * padded texture.
 */
#include "ModVirtualTexture.h"

#include "Engine/TextureDefines.h"
#include "ImageCore.h"
#include "Misc/SecureHash.h"
#include "Serialization/BulkData.h"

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

FGrid GridFor(const FMipView& Mip, int32 TileSize)
{
	const uint32 Width = FMath::DivideAndRoundUp(Mip.Width, TileSize);
	const uint32 Height = FMath::DivideAndRoundUp(Mip.Height, TileSize);
	const uint32 Edge = FMath::RoundUpToPowerOfTwo(FMath::Max(Width, Height));
	return {Width, Height, Edge * Edge};
}

int32 PageBytes(const FDescription& Desc, EPixelFormat Format)
{
	const int32 Edge = Desc.TileSize + Desc.Border * 2;
	return static_cast<int32>(EncodedSize(Format, {Edge, Edge, 1, {}}));
}

void WriteGrid(FArchive& Ar, FGrid Grid)
{
	TArray<uint32> Starts;
	TArray<uint32> Offsets;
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

void WriteDirectory(FArchive& Ar, const FDescription& Desc, TConstArrayView<FMipView> Levels, uint32 TileBytes)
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
	for (int32 Level = 0; Level < Levels.Num(); ++Level)
	{
		ChunkIndices.Add(Level);
		ChunkBases.Add(ChunkHeaderBytes);
	}
	Ar << bCooked << One << One << One << TileSize << Border << LayerOffsets;
	Ar << Count << Width << Height << ChunkIndices << ChunkBases << Count;
	for (const FMipView& Level : Levels)
	{
		WriteGrid(Ar, GridFor(Level, TileSize));
	}
	// The explicit per-tile offset arrays are empty for fixed-size hardware blocks.
	int32 Empty = 0;
	Ar << Empty << Empty << Empty;
}

bool WriteChunk(FArchive& Ar, TArray<uint8>& Bytes, const FDescription& Desc, const FMipView& Level,
                EPixelFormat Format, bool bDxt5Normals)
{
	const FGrid Grid = GridFor(Level, Desc.TileSize);
	uint32 Total = ChunkHeaderBytes + PageBytes(Desc, Format) * Grid.Width * Grid.Height;
	uint32 FirstPage = ChunkHeaderBytes;
	uint8 RawGpu = 4;
	FSHAHash Hash;
	const int64 HashPosition = Ar.Tell();
	Ar << Hash << Total << FirstPage << RawGpu << FirstPage;

	// UE binds the inline bulk offset to the owning package chunk on load. The VT uploader can
	// therefore reopen the backing .uexp or Zen export bundle independently on a page request.
	uint32 Flags = BULKDATA_ForceInlinePayload;
	int64 Offset = 0;
	Ar << Flags << Total << Total << Offset;
	const int64 Start = Ar.Tell();
	uint32 Header = 0;
	Ar << Header;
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
	const int64 End = Ar.Tell();
	if (Ar.IsError() || End - Start != Total)
	{
		return false;
	}
	FSHA1::HashBuffer(Bytes.GetData() + Start, Total, Hash.Hash);
	Ar.Seek(HashPosition);
	Ar << Hash;
	Ar.Seek(End);
	return !Ar.IsError();
}
} // namespace VirtualPages

int64 VirtualTextureBound(const FDescription& Desc, TConstArrayView<FMipView> Levels, EPixelFormat Format)
{
	const int64 TileBytes = VirtualPages::PageBytes(Desc, Format);
	int64 Bytes = 0;
	for (const FMipView& Mip : Levels)
	{
		const auto Grid = VirtualPages::GridFor(Mip, Desc.TileSize);
		Bytes += 256 + int64(Grid.End) * 8 + TileBytes * Grid.Width * Grid.Height;
	}
	return Bytes;
}

bool WriteVirtualTexture(FArchive& Output, TArray<uint8>& Bytes, const FDescription& Desc,
                         TConstArrayView<FMipView> Levels, EPixelFormat Format, bool bDxt5Normals)
{
	// The final 1x1 mip supplies a linear fallback before the coarsest tile has been streamed.
	alignas(16) uint8 Sample[16]{};
	const FMipView& Smallest = Levels.Last();
	if (Smallest.Bytes.Num() > static_cast<int32>(sizeof(Sample)))
	{
		return false;
	}
	FMemory::Memcpy(Sample, Smallest.Bytes.GetData(), Smallest.Bytes.Num());
	FLinearColor Fallback = ERawImageFormat::GetOnePixelLinear(Sample, static_cast<ERawImageFormat::Type>(Desc.Format),
	                                                           static_cast<EGammaSpace>(Desc.Gamma));
	if (!FMath::IsFinite(Fallback.R) || !FMath::IsFinite(Fallback.G) || !FMath::IsFinite(Fallback.B) ||
	    !FMath::IsFinite(Fallback.A))
	{
		return false;
	}

	if (Desc.Usage == EUsage::Normal)
	{
		Fallback.A = bDxt5Normals ? Fallback.R : Fallback.G;
	}
	VirtualPages::WriteDirectory(Output, Desc, Levels, VirtualPages::PageBytes(Desc, Format));
	FString Name(GetPixelFormatString(Format));
	int32 Count = Levels.Num();
	Output << Name << Fallback << Count;
	for (const FMipView& Level : Levels)
	{
		if (!VirtualPages::WriteChunk(Output, Bytes, Desc, Level, Format, bDxt5Normals))
		{
			return false;
		}
	}
	return true;
}
} // namespace ModContent::Texture
