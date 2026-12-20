// Copyright (c) 2026 Nelaric Contributors
/** @file ModETCEncoder.cpp
 * @brief Fits ETC2 individual and differential colors and EAC alpha.
 */
#include "ModETCEncoder.h"

#include "Math/UnrealMathUtility.h"

namespace ModContent::Texture::Blocks
{
/// Local helpers shared by the two halves of an ETC2 RGBA block.
namespace ETC
{
/// Row-major source offsets for left, right, top and bottom subblocks.
constexpr int32 Footprints[4][8] = {
    {0, 4, 8, 12, 1, 5, 9, 13},
    {2, 6, 10, 14, 3, 7, 11, 15},
    {0, 4, 1, 5, 2, 6, 3, 7},
    {8, 12, 9, 13, 10, 14, 11, 15},
};

/// ETC color modifiers in encoded selector order.
constexpr int32 Modifiers[8][4] = {
    {2, 8, -2, -8},     {5, 17, -5, -17},   {9, 29, -9, -29},     {13, 42, -13, -42},
    {18, 60, -18, -60}, {24, 80, -24, -80}, {33, 106, -33, -106}, {47, 183, -47, -183},
};

/// Signed channels hold expanded colors, sums and residuals.
struct FRgb
{
	int32 R, G, B;
};

/// The error is measured after expansion, modification and clamping.
struct FColorFit
{
	FRgb Base{};
	int32 Table = 0;
	int32 Error = MAX_int32;
};

/// Expand a differential base using the decoder's bit replication.
int32 ExpandFive(int32 Code)
{
	return (Code << 3) | (Code >> 2);
}

/// Round the eight-texel mean on the selected mode's endpoint grid.
template <int32 Bits> int32 Quantize(int32 Sum)
{
	if constexpr (Bits == 4)
	{
		return 17 * ((FMath::Clamp(Sum, 0, 8 * 255) + 68) / 136);
	}
	else
	{
		// Five-bit expansion uses steps of eight or nine.
		// Compare the sum against eight times the actual midpoint.
		const int32 Lower = FMath::Clamp(Sum * 31 / (8 * 255), 0, 30);
		const int32 A = ExpandFive(Lower);
		const int32 B = ExpandFive(Lower + 1);
		return Sum < 4 * (A + B) ? A : B;
	}
}

/// Fit the base after removing a common modifier from the samples.
template <int32 Bits> FRgb QuantizedBase(FRgb Sum, int32 Modifier)
{
	const int32 Offset = 8 * Modifier;
	return {Quantize<Bits>(Sum.R - Offset), Quantize<Bits>(Sum.G - Offset), Quantize<Bits>(Sum.B - Offset)};
}

/// Reconstruct an ETC2 palette entry with byte saturation.
FRgb Decode(FRgb Base, int32 Modifier)
{
	return {FMath::Clamp(Base.R + Modifier, 0, 255), FMath::Clamp(Base.G + Modifier, 0, 255),
	        FMath::Clamp(Base.B + Modifier, 0, 255)};
}

/// Measure the squared distance in the input color space.
int32 Distance(FRgb Source, FRgb Decoded)
{
	return FMath::Square(Source.R - Decoded.R) + FMath::Square(Source.G - Decoded.G) +
	       FMath::Square(Source.B - Decoded.B);
}

/// Four reconstructed colors in selector order.
struct FPalette
{
	FRgb Colors[4];

	/// Expand the palette once for all eight texels.
	FPalette(FRgb Base, int32 Table)
	{
		for (int32 Index = 0; Index < 4; ++Index)
		{
			Colors[Index] = Decode(Base, Modifiers[Table][Index]);
		}
	}

	/// Resolve ties in favor of the lowest selector.
	int32 Nearest(FRgb Source) const
	{
		const int32 A = Distance(Source, Colors[0]);
		const int32 B = Distance(Source, Colors[1]);
		const int32 C = Distance(Source, Colors[2]);
		const int32 D = Distance(Source, Colors[3]);
		return FMath::Min(A, B) <= FMath::Min(C, D) ? (A <= B ? 0 : 1) : (C <= D ? 2 : 3);
	}
};

/// Separate channels let the compiler score several texels together.
struct FSamples
{
	int32 R[8], G[8], B[8];
	FRgb Sum{};
	bool bUniform = true;

	/// Gather once for both individual and differential fitting.
	FSamples(const FColor* Colors, const int32* Offsets)
	{
		for (int32 Index = 0; Index < 8; ++Index)
		{
			const FColor& C = Colors[Offsets[Index]];
			R[Index] = C.R;
			G[Index] = C.G;
			B[Index] = C.B;
			Sum.R += C.R;
			Sum.G += C.G;
			Sum.B += C.B;
			bUniform = bUniform && C.R == R[0] && C.G == G[0] && C.B == B[0];
		}
	}

	/// Read the signed RGB triple at a subblock position.
	FRgb Get(int32 Index) const
	{
		return {R[Index], G[Index], B[Index]};
	}
};

/// Score all four possible selectors without packing intermediate bits.
void TryColor(const FSamples& Samples, FRgb Base, int32 Table, FColorFit& Best)
{
	const FPalette Palette(Base, Table);
	int32 Error = 0;
	for (int32 Index = 0; Index < 8; ++Index)
	{
		const FRgb Source = Samples.Get(Index);
		const int32 A = Distance(Source, Palette.Colors[0]);
		const int32 B = Distance(Source, Palette.Colors[1]);
		const int32 C = Distance(Source, Palette.Colors[2]);
		const int32 D = Distance(Source, Palette.Colors[3]);
		Error += FMath::Min(FMath::Min(A, B), FMath::Min(C, D));
	}
	if (Error < Best.Error)
	{
		Best = {Base, Table, Error};
	}
}

// Removing each possible modifier before rounding gives the closest
// representable color for a uniform subblock, even at saturated edges.
template <int32 Bits> FColorFit FitUniform(FRgb Source, FRgb Sum)
{
	FColorFit Best;
	for (int32 Table = 0; Table < 8; ++Table)
	{
		for (const int32 Modifier : Modifiers[Table])
		{
			const FRgb Base = QuantizedBase<Bits>(Sum, Modifier);
			const int32 Error = 8 * Distance(Source, Decode(Base, Modifier));
			if (Error < Best.Error)
			{
				Best = {Base, Table, Error};
				if (Error == 0)
				{
					return Best;
				}
			}
		}
	}
	return Best;
}

/// Pick the best modifier table for an expanded endpoint.
FColorFit FitTables(const FSamples& Samples, FRgb Base)
{
	FColorFit Best;
	for (int32 Table = 0; Table < 8; ++Table)
	{
		TryColor(Samples, Base, Table, Best);
	}
	return Best;
}

/// Fit one endpoint and table, keeping the rounded mean as a baseline.
template <int32 Bits> FColorFit FitColor(const FSamples& Samples)
{
	const FRgb Sum = Samples.Sum;
	if (Samples.bUniform)
	{
		return FitUniform<Bits>(Samples.Get(0), Sum);
	}

	const FRgb Base = QuantizedBase<Bits>(Sum, 0);
	FColorFit Best = FitTables(Samples, Base);
	if (Best.Error == 0)
	{
		return Best;
	}

	// Refit the endpoint once with the selected, clipped colors. This
	// corrects channel bias where the same modifier clips only one channel.
	const int32 Table = Best.Table;
	const FPalette Palette(Base, Table);
	FRgb Adjusted = Sum;
	for (int32 Index = 0; Index < 8; ++Index)
	{
		const FRgb Decoded = Palette.Colors[Palette.Nearest(Samples.Get(Index))];
		Adjusted.R += Base.R - Decoded.R;
		Adjusted.G += Base.G - Decoded.G;
		Adjusted.B += Base.B - Decoded.B;
	}
	const FRgb Refit = QuantizedBase<Bits>(Adjusted, 0);
	if (Refit.R != Base.R || Refit.G != Base.G || Refit.B != Base.B)
	{
		TryColor(Samples, Refit, Table, Best);
	}

	// Probe both sides of nearby quantization boundaries. Each offset can
	// cross a different subset of the three channel boundaries.
	constexpr int32 Step = Bits == 4 ? 5 : 3;
	constexpr int32 Shifts[] = {-Step, Step};
	for (const int32 Shift : Shifts)
	{
		const FRgb Probe = QuantizedBase<Bits>(Sum, Shift);
		if (Probe.R != Base.R || Probe.G != Base.G || Probe.B != Base.B)
		{
			TryColor(Samples, Probe, Table, Best);
		}
	}
	return Best;
}

/// Fits for the two halves of one vertical or horizontal split.
struct FColorPair
{
	FColorFit First;
	FColorFit Second;
	bool bDifferential;

	/// Each fit has eight samples with at most three byte residuals.
	int32 Error() const
	{
		return First.Error + Second.Error;
	}
};

// The second five-bit code must equal the first plus a signed three-bit
// delta. An overflowing sum would select a different ETC2 mode. Share
// the correction between the endpoints to minimize their squared shift.
// A clipped delta moves both endpoints inward, keeping each in 0..31.
void ConstrainChannel(int32& First, int32& Second)
{
	const int32 A = First >> 3;
	const int32 B = Second >> 3;
	const int32 Delta = FMath::Clamp(B - A, -4, 3);
	const int32 Start = (A + B - Delta) / 2;
	First = ExpandFive(Start);
	Second = ExpandFive(Start + Delta);
}

/// A projected endpoint may need a different table and selectors.
void ConstrainBases(const FSamples& Left, const FSamples& Right, FColorPair& Pair)
{
	FRgb A = Pair.First.Base;
	FRgb B = Pair.Second.Base;
	ConstrainChannel(A.R, B.R);
	ConstrainChannel(A.G, B.G);
	ConstrainChannel(A.B, B.B);
	if (Distance(A, Pair.First.Base) != 0)
	{
		Pair.First = FitTables(Left, A);
	}
	if (Distance(B, Pair.Second.Base) != 0)
	{
		Pair.Second = FitTables(Right, B);
	}
}

/// Compare both modes on their decoded colors, retaining individual ties.
FColorPair FitPair(const FColor* Colors, int32 Flip)
{
	const FSamples First(Colors, Footprints[2 * Flip]);
	const FSamples Second(Colors, Footprints[2 * Flip + 1]);
	const FColorPair Individual{FitColor<4>(First), FitColor<4>(Second), false};
	if (Individual.Error() == 0)
	{
		return Individual;
	}

	FColorPair Differential{FitColor<5>(First), FitColor<5>(Second), true};
	ConstrainBases(First, Second, Differential);
	return Differential.Error() < Individual.Error() ? Differential : Individual;
}

/// Store the base plus delta or two independently replicated nibbles.
uint8 PackChannel(int32 First, int32 Second, bool bDifferential)
{
	if (bDifferential)
	{
		const int32 Delta = (Second >> 3) - (First >> 3);
		return static_cast<uint8>((First & 0xf8) | (Delta & 7));
	}
	return static_cast<uint8>((First & 0xf0) | (Second & 0x0f));
}

/// ETC uses column-major bits in separate magnitude and sign planes.
uint32 ColorSelectors(const FColor* Colors, const int32* Offsets, const FColorFit& Fit)
{
	const FPalette Palette(Fit.Base, Fit.Table);
	uint32 Bits = 0;
	for (int32 Index = 0; Index < 8; ++Index)
	{
		const int32 Offset = Offsets[Index];
		const FColor& C = Colors[Offset];
		const uint32 Code = static_cast<uint32>(Palette.Nearest({C.R, C.G, C.B}));
		const int32 Bit = (Offset & 3) * 4 + (Offset >> 2);
		Bits |= ((Code & 1u) | ((Code & 2u) << 15)) << Bit;
	}
	return Bits;
}

/// Each EAC table pairs its negative entries with their complements.
struct FAlphaTable
{
	int32 Id;
	int32 Negative[4];
};

/// A sparse mask table followed by progressively narrower ramp tables.
constexpr FAlphaTable AlphaTables[] = {
    {13, {-1, -2, -3, -10}}, {0, {-3, -6, -9, -15}}, {2, {-2, -5, -8, -13}},  {4, {-3, -6, -8, -12}},
    {5, {-3, -7, -9, -11}},  {9, {-2, -5, -8, -10}}, {11, {-2, -5, -7, -10}}, {15, {-3, -5, -7, -9}},
};

/// Best EAC parameters and the signed error for one center adjustment.
struct FAlphaFit
{
	const FAlphaTable* Table = nullptr;
	int32 Center = 0;
	int32 Multiplier = 0;
	int32 Error = MAX_int32;
	int32 Residual = 0;
	uint64 Selectors = 0;
};

/// Fit exact nearest levels using a three-step search of sorted midpoints.
void TryAlpha(const int32* Alpha, const FAlphaTable& Table, int32 Center, int32 Multiplier, FAlphaFit& Best)
{
	int32 Levels[8];
	for (int32 Index = 0; Index < 4; ++Index)
	{
		const int32 Offset = Table.Negative[Index] * Multiplier;
		Levels[3 - Index] = FMath::Max(Center + Offset, 0);
		Levels[4 + Index] = FMath::Min(Center - Offset - Multiplier, 255);
	}

	int32 Midpoints[7];
	for (int32 Index = 0; Index < 7; ++Index)
	{
		Midpoints[Index] = (Levels[Index] + Levels[Index + 1]) / 2;
	}
	constexpr uint64 Codes[8] = {3, 2, 1, 0, 4, 5, 6, 7};
	int32 Error = 0;
	int32 Residual = 0;
	uint64 Selectors = 0;
	for (int32 Index = 0; Index < 16; ++Index)
	{
		const int32 A = Alpha[Index];
		int32 Level = A > Midpoints[3] ? 4 : 0;
		Level += A > Midpoints[Level + 1] ? 2 : 0;
		Level += A > Midpoints[Level] ? 1 : 0;
		const int32 Delta = A - Levels[Level];
		Error += Delta * Delta;
		Residual += Delta;
		Selectors = (Selectors << 3) | Codes[Level];
	}
	if (Error < Best.Error)
	{
		Best = {&Table, Center, Multiplier, Error, Residual, Selectors};
	}
}

/// The positive extreme is one step shorter than the negative extreme.
int32 AlphaCenter(int32 Low, int32 High, int32 Multiplier)
{
	return FMath::Min((Low + High + Multiplier) / 2, 255);
}
} // namespace ETC

void EncodeEtcColor(const FColor* Colors, uint8* Block)
{
	using namespace ETC;
	int32 Flip = 0;
	FColorPair Best = FitPair(Colors, Flip);
	if (Best.Error() > 0)
	{
		const FColorPair Horizontal = FitPair(Colors, 1);
		if (Horizontal.Error() < Best.Error())
		{
			Best = Horizontal;
			Flip = 1;
		}
	}

	const FRgb A = Best.First.Base;
	const FRgb B = Best.Second.Base;
	Block[0] = PackChannel(A.R, B.R, Best.bDifferential);
	Block[1] = PackChannel(A.G, B.G, Best.bDifferential);
	Block[2] = PackChannel(A.B, B.B, Best.bDifferential);
	Block[3] =
	    static_cast<uint8>((Best.First.Table << 5) | (Best.Second.Table << 2) | (Best.bDifferential ? 2 : 0) | Flip);
	const uint32 Selectors = ColorSelectors(Colors, Footprints[2 * Flip], Best.First) |
	                         ColorSelectors(Colors, Footprints[2 * Flip + 1], Best.Second);
	for (int32 Byte = 0; Byte < 4; ++Byte)
	{
		Block[4 + Byte] = static_cast<uint8>(Selectors >> (24 - Byte * 8));
	}
}

void EncodeEtcAlpha(const FColor* Colors, uint8* Block)
{
	using namespace ETC;
	int32 Alpha[16];
	int32 Low = 255;
	int32 High = 0;
	for (int32 Index = 0; Index < 16; ++Index)
	{
		const int32 A = Colors[(Index & 3) * 4 + (Index >> 2)].A;
		Alpha[Index] = A;
		Low = FMath::Min(Low, A);
		High = FMath::Max(High, A);
	}
	if (Low == High)
	{
		// A zero multiplier reproduces the center for all ETC2 alpha codes.
		Block[0] = static_cast<uint8>(Low);
		for (int32 Byte = 1; Byte < 8; ++Byte)
		{
			Block[Byte] = 0;
		}
		return;
	}

	// Preserve the original mask fit, including lossless binary coverage.
	const int32 Range = High - Low;
	const int32 MaskScale = FMath::DivideAndRoundUp(Range, 19);
	FAlphaFit Best;
	TryAlpha(Alpha, AlphaTables[0], AlphaCenter(Low, High, MaskScale), MaskScale, Best);
	if (Best.Error > 0)
	{
		for (int32 Index = 1; Index < static_cast<int32>(UE_ARRAY_COUNT(AlphaTables)); ++Index)
		{
			const FAlphaTable& Table = AlphaTables[Index];
			const int32 Span = -2 * Table.Negative[3] - 1;
			const int32 Scale = FMath::Clamp((Range + Span / 2) / Span, 1, 15);
			TryAlpha(Alpha, Table, AlphaCenter(Low, High, Scale), Scale, Best);
		}

		// Refine only the winning table and then remove mean residual bias.
		const FAlphaTable& Table = *Best.Table;
		const int32 Scale = Best.Multiplier;
		if (Scale > 1)
		{
			TryAlpha(Alpha, Table, AlphaCenter(Low, High, Scale - 1), Scale - 1, Best);
		}
		if (Scale < 15)
		{
			TryAlpha(Alpha, Table, AlphaCenter(Low, High, Scale + 1), Scale + 1, Best);
		}
		const int32 Bias = (Best.Residual + (Best.Residual < 0 ? -8 : 8)) / 16;
		if (Bias != 0)
		{
			TryAlpha(Alpha, Table, FMath::Clamp(Best.Center + Bias, 0, 255), Best.Multiplier, Best);
		}
	}

	Block[0] = static_cast<uint8>(Best.Center);
	Block[1] = static_cast<uint8>((Best.Multiplier << 4) | Best.Table->Id);
	for (int32 Byte = 0; Byte < 6; ++Byte)
	{
		Block[2 + Byte] = static_cast<uint8>(Best.Selectors >> (40 - Byte * 8));
	}
}
} // namespace ModContent::Texture::Blocks
