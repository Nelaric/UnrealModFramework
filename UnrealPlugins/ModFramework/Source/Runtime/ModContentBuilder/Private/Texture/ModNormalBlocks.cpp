// Copyright (c) 2026 Nelaric Contributors
/** @file ModNormalBlocks.cpp
 * @brief Fits independent X and Y weights to a 4x4 normal footprint.
 */
#include "ModNormalBlocks.h"

#include "ModASTCEncoder.h"

#include "Math/UnrealMathUtility.h"

namespace ModContent::Texture::Blocks
{
namespace Normal
{
// Mode 0x452 has two 4x4 weight planes, five weights per axis and
// eight four-bit direct RGBA endpoints. The red and green samples
// need independent indices even when a texture has no transparency.
struct FAxis
{
	uint8 Pair = 0;
	uint8 Indices[16]{};
	int32 Error = MAX_int32;
};

template <uint8 FColor::*Channel> FAxis FitAxis(const FColor* Colors)
{
	int32 Min = 255;
	int32 Max = 0;
	for (int32 I = 0; I < 16; ++I)
	{
		Min = FMath::Min(Min, int32(Colors[I].*Channel));
		Max = FMath::Max(Max, int32(Colors[I].*Channel));
	}

	FAxis Best;
	const int32 Low = (Min + 8) / 17;
	const int32 High = (Max + 8) / 17;
	for (int32 A = FMath::Max(0, Low - 1); A <= FMath::Min(15, Low + 1); ++A)
	{
		for (int32 B = FMath::Max(A, High - 1); B <= FMath::Min(15, High + 1); ++B)
		{
			const int32 Base = A * 17;
			const int32 Range = (B - A) * 17;
			int32 Palette[5];
			for (int32 K = 0; K < 5; ++K)
			{
				const int32 Value = ((4 * Base + K * Range) * 257 + 2) / 4;
				Palette[K] = (Value * 255 + 32768) >> 16;
			}
			FAxis Trial;
			Trial.Pair = uint8(A | (B << 4));
			Trial.Error = 0;
			for (int32 I = 0; I < 16 && Trial.Error < Best.Error; ++I)
			{
				const int32 V = Colors[I].*Channel;
				const int32 Index = Range ? FMath::Clamp(((V - Base) * 4 + Range / 2) / Range, 0, 4) : 0;
				Trial.Error += FMath::Square(V - Palette[Index]);
				Trial.Indices[I] = uint8(Index);
			}
			if (Trial.Error < Best.Error)
			{
				Best = Trial;
				if (!Best.Error)
				{
					return Best;
				}
			}
		}
	}
	return Best;
}

// ASTC bounded integer sequence encoding packs three quints in seven
// bits. The final two quints only use the five low bits with C = 0.
uint8 PackQuints(int32 A, int32 B, int32 C)
{
	if (C < 4)
	{
		if (B < 4)
		{
			return uint8(A | (B << 3) | (C << 5));
		}
		return uint8(A < 4 ? 5 | (A << 3) | (C << 5) : 6 | (C << 3));
	}
	if (B == 4)
	{
		return uint8(A == 4 ? 7 : 39 | (A << 3));
	}
	return uint8(6 | (A & 1) | (B << 3) | ((3 - (A >> 1)) << 5));
}

uint8 Reverse(uint8 Value)
{
	Value = ((Value & 0x55) << 1) | ((Value & 0xaa) >> 1);
	Value = ((Value & 0x33) << 2) | ((Value & 0xcc) >> 2);
	return uint8((Value << 4) | (Value >> 4));
}
} // namespace Normal

void EncodeNormalAstc(const FColor* Colors, bool bDxt5Normals, uint8* Output)
{
	// Constant normals fit exactly in an LDR void-extent block.
	const uint8 FirstX = Colors[0].R;
	const uint8 FirstY = Colors[0].G;
	int32 Equal = 1;
	while (Equal < 16 && Colors[Equal].R == FirstX && Colors[Equal].G == FirstY)
	{
		++Equal;
	}
	if (Equal == 16)
	{
		Output[0] = 0xfc;
		Output[1] = 0xfd;
		for (int32 I = 2; I < 8; ++I)
		{
			Output[I] = 0xff;
		}
		Output[8] = Output[9] = bDxt5Normals ? 255 : FirstX;
		Output[10] = Output[11] = FirstY;
		Output[12] = Output[13] = 255;
		Output[14] = Output[15] = bDxt5Normals ? FirstX : FirstY;
		return;
	}

	const Normal::FAxis X = Normal::FitAxis<&FColor::R>(Colors);
	const Normal::FAxis Y = Normal::FitAxis<&FColor::G>(Colors);

	const int32 Error = X.Error + Y.Error;
	if (Error && TryEncodeNormalLine(Colors, bDxt5Normals, Error, Output))
	{
		return;
	}

	// In RG and RA layouts the secondary plane selects R. In AG
	// layouts it selects A. The other plane always carries Y.
	const uint8 Endpoints[] = {bDxt5Normals ? uint8(255) : X.Pair, Y.Pair, 255, bDxt5Normals ? X.Pair : Y.Pair};
	Output[0] = 0x52;
	Output[1] = 0x84;
	Output[2] = 1;
	for (int32 I = 0; I < 4; ++I)
	{
		Output[2 + I] |= uint8(Endpoints[I] << 1);
		Output[3 + I] = Endpoints[I] >> 7;
	}
	Output[6] |= bDxt5Normals ? 3 << 3 : 0;

	uint8 Quints[33]{};
	for (int32 I = 0; I < 16; ++I)
	{
		Quints[I * 2] = Y.Indices[I];
		Quints[I * 2 + 1] = X.Indices[I];
	}
	uint32 Bits = 0;
	int32 Used = 0;
	int32 Byte = 15;
	for (int32 I = 0; I < 32; I += 3)
	{
		Bits |= uint32(Normal::PackQuints(Quints[I], Quints[I + 1], Quints[I + 2])) << Used;
		Used += I == 30 ? 5 : 7;
		if (Used >= 8)
		{
			Output[Byte--] = Normal::Reverse(uint8(Bits));
			Used -= 8;
			Bits >>= 8;
		}
	}
	Output[6] |= Normal::Reverse(uint8(Bits));
}
} // namespace ModContent::Texture::Blocks
