// Copyright (c) 2026 Nelaric Contributors
/** @file ModTextureBlocks.cpp
 * @brief Fits color endpoints to each 4x4 footprint and encodes native BCn
 * or ASTC texels.
 * @details Each output block is independent. Edge texels are replicated for
 * the partial blocks
 * at the end of a mip pyramid. Encoders consume display-coded bytes after
 * mip generation.
 */
#include "ModTextureBlocks.h"

#include "Async/ParallelFor.h"

namespace ModContent::Texture
{
namespace Blocks
{
/// Endpoints in the same RGBA coordinate space as the input texels.
struct FSegment
{
	FColor First;
	FColor Last;
};

int32 SquaredError(FColor A, FColor B, bool bAlpha)
{
	return FMath::Square(A.R - B.R) + FMath::Square(A.G - B.G) + FMath::Square(A.B - B.B) +
	       (bAlpha ? FMath::Square(A.A - B.A) : 0);
}

FColor Farthest(const FColor* Colors, FColor Start, bool bAlpha)
{
	FColor Result = Start;
	int32 MaxError = 0;
	for (int32 I = 0; I < 16; ++I)
	{
		const int32 Error = SquaredError(Colors[I], Start, bAlpha);
		if (Error > MaxError)
		{
			MaxError = Error;
			Result = Colors[I];
		}
	}
	return Result;
}

FSegment Fit(const FColor* Colors, bool bAlpha)
{
	// Two farthest-point passes preserve correlations between channels, including inverse gradients.
	const FColor First = Farthest(Colors, Colors[0], bAlpha);
	return {First, Farthest(Colors, First, bAlpha)};
}

uint16 Pack565(FColor Color)
{
	return static_cast<uint16>(((Color.R * 31 + 127) / 255) << 11 | ((Color.G * 63 + 127) / 255) << 5 |
	                           ((Color.B * 31 + 127) / 255));
}

FColor Unpack565(uint16 Code)
{
	const uint8 R = Code >> 11;
	const uint8 G = (Code >> 5) & 63;
	const uint8 B = Code & 31;
	return FColor((R << 3) | (R >> 2), (G << 2) | (G >> 4), (B << 3) | (B >> 2));
}

void EncodeColor(const FColor* Colors, uint8* Output)
{
	const FSegment Endpoints = Fit(Colors, false);
	uint16 A = Pack565(Endpoints.First);
	uint16 B = Pack565(Endpoints.Last);
	if (A < B)
	{
		Swap(A, B);
	}
	// Strict ordering keeps BC1 in four-color mode even for a flat block.
	if (A == B)
	{
		if (A < MAX_uint16)
		{
			++A;
		}
		else
		{
			--B;
		}
	}
	FColor Palette[4] = {Unpack565(A), Unpack565(B)};
	for (int32 Index = 2; Index <= 3; ++Index)
	{
		const FColor P = Palette[Index - 2];
		const FColor Q = Palette[3 - Index];
		Palette[Index] = FColor((P.R * 2 + Q.R) / 3, (P.G * 2 + Q.G) / 3, (P.B * 2 + Q.B) / 3);
	}
	uint32 Indices = 0;
	for (int32 I = 0; I < 16; ++I)
	{
		uint32 Best = 0;
		int32 Error = MAX_int32;
		for (uint32 J = 0; J < 4; ++J)
		{
			const int32 Candidate = SquaredError(Colors[I], Palette[J], false);
			if (Candidate < Error)
			{
				Best = J;
				Error = Candidate;
			}
		}
		Indices |= Best << (2 * I);
	}
	FMemory::Memcpy(Output, &A, 2);
	FMemory::Memcpy(Output + 2, &B, 2);
	FMemory::Memcpy(Output + 4, &Indices, 4);
}

void EncodeChannel(const FColor* Colors, uint8 FColor::*Channel, uint8* Output)
{
	uint8 Low = 255;
	uint8 High = 0;
	for (int32 I = 0; I < 16; ++I)
	{
		Low = FMath::Min(Low, Colors[I].*Channel);
		High = FMath::Max(High, Colors[I].*Channel);
	}
	uint64 Block = High | (Low << 8);
	const int32 Span = High - Low;
	if (Span != 0)
	{
		for (int32 I = 0; I < 16; ++I)
		{
			const int32 Step = ((High - Colors[I].*Channel) * 7 + Span / 2) / Span;
			const uint64 Index = Step == 0 ? 0 : Step == 7 ? 1 : Step + 1;
			Block |= Index << (16 + 3 * I);
		}
	}
	FMemory::Memcpy(Output, &Block, sizeof(Block));
}

uint8 ReverseByte(uint8 Value)
{
	Value = ((Value & 0x55) << 1) | ((Value & 0xaa) >> 1);
	Value = ((Value & 0x33) << 2) | ((Value & 0xcc) >> 2);
	return (Value >> 4) | (Value << 4);
}

void EncodeAstc(const FColor* Colors, bool bAlpha, uint8* Output)
{
	// Single partition, one weight per texel. Direct LDR endpoints fit in eight bits each,
	// with two-bit weights for RGBA and three-bit weights for RGB.
	FSegment Segment = Fit(Colors, bAlpha);
	FColor& A = Segment.First;
	FColor& B = Segment.Last;
	if (A.R + A.G + A.B > B.R + B.G + B.B)
	{
		Swap(A, B);
	}
	FMemory::Memzero(Output, 16);
	Output[0] = bAlpha ? 0x42 : 0x53;
	const uint32 Mode = bAlpha ? 12u : 8u;
	Output[1] = static_cast<uint8>(Mode << 5);
	Output[2] = static_cast<uint8>(Mode >> 3);
	const uint8 Channels[] = {A.R, B.R, A.G, B.G, A.B, B.B, A.A, B.A};
	const int32 NumEndpoints = bAlpha ? 8 : 6;
	for (int32 I = 0; I < NumEndpoints; ++I)
	{
		Output[I + 2] |= Channels[I] << 1;
		Output[I + 3] = Channels[I] >> 7;
	}

	const int32 Bits = bAlpha ? 2 : 3;
	const int32 MaxWeight = (1 << Bits) - 1;
	const int32 Denominator = FMath::Max(1, SquaredError(A, B, bAlpha));
	uint64 Weights = 0;
	for (int32 I = 0; I < 16; ++I)
	{
		const FColor C = Colors[I];
		const int32 Projection = (C.R - A.R) * (B.R - A.R) + (C.G - A.G) * (B.G - A.G) + (C.B - A.B) * (B.B - A.B) +
		                         (bAlpha ? (C.A - A.A) * (B.A - A.A) : 0);
		const int32 Quantized = (FMath::Clamp(Projection, 0, Denominator) * MaxWeight + Denominator / 2) / Denominator;
		Weights |= static_cast<uint64>(Quantized) << (Bits * I);
	}
	// Weight bits grow downwards from bit 127 while endpoints grow upwards from bit 17.
	for (int32 I = 0; I < Bits * 2; ++I)
	{
		Output[15 - I] = ReverseByte(static_cast<uint8>(Weights >> (I * 8)));
	}
}

// ETC2 individual mode uses independent endpoints and modifier tables for two vertical subblocks.
// Payload words are big-endian, while selector positions advance down a column first.
void EncodeEtcColor(const FColor* Colors, uint8* Block)
{
	constexpr int32 Modifiers[8][2] = {{2, 8}, {5, 17}, {9, 29}, {13, 42}, {18, 60}, {24, 80}, {33, 106}, {47, 183}};
	uint32 Selectors = 0;
	FMemory::Memzero(Block, 4);
	for (int32 Part = 0; Part < 2; ++Part)
	{
		const FColor* Start = Colors + Part * 2;
		int32 R = 0, G = 0, B = 0;
		for (int32 N = 0; N < 8; ++N)
		{
			const FColor& C = Start[(N >> 1) * 4 + (N & 1)];
			R += C.R;
			G += C.G;
			B += C.B;
		}
		R = (R + 68) / 136;
		G = (G + 68) / 136;
		B = (B + 68) / 136;
		Block[0] |= R << (4 - Part * 4);
		Block[1] |= G << (4 - Part * 4);
		Block[2] |= B << (4 - Part * 4);
		const int32 Center = 17 * (R + 2 * G + B);
		int32 Offsets[8];
		int32 Spread = 0;
		for (int32 N = 0; N < 8; ++N)
		{
			const FColor& C = Start[(N & 3) * 4 + (N >> 2)];
			Offsets[N] = (C.R + 2 * C.G + C.B - Center) / 4;
			Spread = FMath::Max(Spread, FMath::Abs(Offsets[N]));
		}
		int32 Table = 0;
		while (Table < 7 && 2 * Spread > Modifiers[Table][1] + Modifiers[Table + 1][1])
		{
			++Table;
		}
		Block[3] |= Table << (5 - Part * 3);
		for (int32 N = 0; N < 8; ++N)
		{
			const uint32 Bit = N + Part * 8;
			if (Offsets[N] < 0)
			{
				Selectors |= 1u << (Bit + 16);
			}
			if (2 * FMath::Abs(Offsets[N]) > Modifiers[Table][0] + Modifiers[Table][1])
			{
				Selectors |= 1u << Bit;
			}
		}
	}
	for (int32 Byte = 0; Byte < 4; ++Byte)
	{
		Block[4 + Byte] = static_cast<uint8>(Selectors >> (24 - Byte * 8));
	}
}

void EncodeEtcAlpha(const FColor* Colors, uint8* Block)
{
	// EAC table 13 includes a zero delta, which preserves flat alpha and common binary masks.
	constexpr int32 Modifiers[] = {-1, -2, -3, -10, 0, 1, 2, 9};
	int32 Min = 255, Max = 0;
	for (int32 Index = 0; Index < 16; ++Index)
	{
		Min = FMath::Min(Min, int32(Colors[Index].A));
		Max = FMath::Max(Max, int32(Colors[Index].A));
	}
	const int32 Multiplier = FMath::DivideAndRoundUp(Max - Min, 19);
	const int32 Center = FMath::Clamp((Max + Min + Multiplier) / 2, 0, 255);
	Block[0] = static_cast<uint8>(Center);
	Block[1] = static_cast<uint8>((Multiplier << 4) | 13);
	uint64 Selectors = 0;
	for (int32 Id = 0; Id < 16; ++Id)
	{
		const int32 A = Colors[(Id & 3) * 4 + (Id >> 2)].A;
		int32 Best = 0, BestError = MAX_int32;
		for (int32 Code = 0; Code < 8; ++Code)
		{
			const int32 Delta = FMath::Abs(FMath::Clamp(Center + Modifiers[Code] * Multiplier, 0, 255) - A);
			if (Delta < BestError)
			{
				Best = Code;
				BestError = Delta;
			}
		}
		Selectors = (Selectors << 3) | Best;
	}
	for (int32 Byte = 0; Byte < 6; ++Byte)
	{
		Block[2 + Byte] = static_cast<uint8>(Selectors >> (40 - 8 * Byte));
	}
}

void EncodeBlock(EPixelFormat Format, const FColor* Colors, EUsage Usage, uint8* Block)
{
	switch (Format)
	{
	case PF_BC4:
		EncodeChannel(Colors, &FColor::R, Block);
		break;
	case PF_BC5:
		EncodeChannel(Colors, &FColor::R, Block);
		EncodeChannel(Colors, &FColor::G, Block + 8);
		break;
	case PF_DXT1:
		EncodeColor(Colors, Block);
		break;
	case PF_DXT5:
		EncodeChannel(Colors, &FColor::A, Block);
		EncodeColor(Colors, Block + 8);
		break;
	case PF_ETC2_RGB:
		EncodeEtcColor(Colors, Block);
		break;
	case PF_ETC2_RGBA:
		EncodeEtcAlpha(Colors, Block);
		EncodeEtcColor(Colors, Block + 8);
		break;
	case PF_ASTC_4x4:
		EncodeAstc(Colors, Usage == EUsage::RGBA || Usage == EUsage::Normal, Block);
		break;
	default:
		checkNoEntry();
	}
}
} // namespace Blocks

void EncodeBlocks(EPixelFormat Format, int32 Width, int32 Height, int32 Planes, TConstArrayView<uint8> Source,
                  EUsage Usage, bool bDxt5Normals, TArrayView<uint8> Output)
{
	const int32 Columns = FMath::DivideAndRoundUp(Width, 4);
	const int32 Rows = FMath::DivideAndRoundUp(Height, 4);
	const int32 BlockSize = GPixelFormats[Format].BlockBytes;
	const int32 PixelSize = Format == PF_BC4 ? 1 : 4;
	ParallelFor(TEXT("ModTexture.EncodeBlocks"), Rows * Planes, FMath::Max(1, 1024 / Columns),
	            [=](int32 Row)
	            {
		            const int32 PlaneBase = (Row / Rows) * Height;
		            const int32 Y = (Row % Rows) * 4;
		            for (int32 Column = 0; Column < Columns; ++Column)
		            {
			            FColor Colors[16];
			            for (int32 I = 0; I < 16; ++I)
			            {
				            const int32 V = PlaneBase + FMath::Min(Y + I / 4, Height - 1);
				            const int32 U = FMath::Min(Column * 4 + I % 4, Width - 1);
				            const uint8* Pixel = Source.GetData() + (V * Width + U) * PixelSize;
				            Colors[I] = PixelSize == 1 ? FColor(Pixel[0], 0, 0)
				                                       : FColor(Pixel[2], Pixel[1], Pixel[0], Pixel[3]);
				            if (Usage == EUsage::Normal)
				            {
					            Colors[I].A = bDxt5Normals ? Colors[I].R : Colors[I].G;
				            }
			            }
			            Blocks::EncodeBlock(Format, Colors, Usage,
			                                Output.GetData() + (Row * Columns + Column) * BlockSize);
		            }
	            });
}
} // namespace ModContent::Texture
