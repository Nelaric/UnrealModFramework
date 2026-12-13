// Copyright (c) 2026 Nelaric Contributors
/** @file ModBCEncoder.cpp
 * @brief Fits BC endpoints and selects indices in decoded byte space.
 * @details Each worker keeps its candidates and fit statistics on the
 * stack. Integer arithmetic gives equal scores the same tie break on
 * every target.
 */
#include "ModBCEncoder.h"

#include "Math/UnrealMathUtility.h"

namespace ModContent::Texture::Blocks
{
namespace BC
{
/// Two endpoint values in selector order.
struct FEndpoints
{
	int32 A;
	int32 B;
};

/// Complete block paired with the squared error of its decoded texels.
struct FBlock
{
	uint64 Bits;
	int32 Error;
};

void StoreBlock(uint64 Bits, uint8* Output)
{
	for (int32 Byte = 0; Byte < 8; ++Byte)
	{
		Output[Byte] = static_cast<uint8>(Bits >> (8 * Byte));
	}
}

/// Normal equations for a fixed set of endpoint interpolation weights.
struct FNormalMatrix
{
	int32 AA;
	int32 AB;
	int32 BB;

	int32 Determinant() const
	{
		return AA * BB - AB * AB;
	}

	// Keep the common denominator until quantization. At most 16
	// samples with weights up to seven keep both products in int32.
	FEndpoints Numerators(int32 TargetA, int32 TargetB) const
	{
		return {BB * TargetA - AB * TargetB, AA * TargetB - AB * TargetA};
	}
};

int32 Distance(FColor X, FColor Y)
{
	return FMath::Square(X.R - Y.R) + FMath::Square(X.G - Y.G) + FMath::Square(X.B - Y.B);
}

FColor Farthest(const FColor* Colors, FColor Start)
{
	FColor Result = Start;
	int32 MaxError = 0;
	for (int32 I = 0; I < 16; ++I)
	{
		const int32 Error = Distance(Colors[I], Start);
		if (Error > MaxError)
		{
			MaxError = Error;
			Result = Colors[I];
		}
	}
	return Result;
}

int32 Pack565(FColor Color)
{
	return ((Color.R * 31 + 127) / 255) << 11 | ((Color.G * 63 + 127) / 255) << 5 | ((Color.B * 31 + 127) / 255);
}

template <int32 Bits> int32 Expand(int32 Code)
{
	return (Code << (8 - Bits)) | (Code >> (2 * Bits - 8));
}

FColor Unpack565(int32 Code)
{
	return FColor(Expand<5>(Code >> 11), Expand<6>((Code >> 5) & 63), Expand<5>(Code & 31));
}

FColor Interpolate(FColor A, FColor B)
{
	return FColor((2 * A.R + B.R) / 3, (2 * A.G + B.G) / 3, (2 * A.B + B.B) / 3);
}

FEndpoints FourColorOrder(int32 First, int32 Last)
{
	int32 A = FMath::Max(First, Last);
	int32 B = FMath::Min(First, Last);
	// Keep one exact endpoint when both quantize to the same code.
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
	return {A, B};
}

FBlock ScoreColor(const FColor* Colors, FEndpoints Codes, bool bSolid)
{
	const FColor A = Unpack565(Codes.A);
	const FColor B = Unpack565(Codes.B);
	const FColor C = Interpolate(A, B);
	const FColor D = Interpolate(B, A);
	const int32 Count = bSolid ? 1 : 16;
	uint32 Indices = 0;
	int32 Error = 0;
	for (int32 I = 0; I < Count; ++I)
	{
		// A selector in the low two bits makes ties favor earlier entries.
		const FColor Pixel = Colors[I];
		const int32 End = FMath::Min(Distance(Pixel, A) * 4, Distance(Pixel, B) * 4 + 1);
		const int32 Mid = FMath::Min(Distance(Pixel, C) * 4 + 2, Distance(Pixel, D) * 4 + 3);
		const int32 Best = FMath::Min(End, Mid);
		Error += Best >> 2;
		Indices |= static_cast<uint32>(Best & 3) << (2 * I);
	}
	if (bSolid)
	{
		Indices *= 0x55555555u;
		Error *= 16;
	}
	const uint64 Endpoints = Codes.A | (static_cast<uint64>(Codes.B) << 16);
	return {Endpoints | (static_cast<uint64>(Indices) << 32), Error};
}

/// Sufficient statistics for texels sharing a palette entry.
struct FCluster
{
	int32 Count;
	int32 R;
	int32 G;
	int32 B;
};

// The sum of squared samples cancels between candidates.
int32 Residual(int32 Count, int32 Sum, int32 Decoded)
{
	return (Count * Decoded - 2 * Sum) * Decoded;
}

template <int32 Bits> FEndpoints FitComponent(const FCluster* Groups, int32 FCluster::*Component, FNormalMatrix Matrix)
{
	const int32 S0 = Groups[0].*Component;
	const int32 S1 = Groups[1].*Component;
	const int32 S2 = Groups[2].*Component;
	const int32 S3 = Groups[3].*Component;
	const int32 Sum = S0 + S1 + S2 + S3;
	const int32 Determinant = Matrix.Determinant();
	const bool bSingleGroup = Determinant == 0;
	// A singular fit has one occupied entry. Bracket its mean and
	// target selector two across all components to allow thirds.
	const FEndpoints Targets =
	    bSingleGroup ? FEndpoints{Sum, Sum} : Matrix.Numerators(3 * (3 * S0 + 2 * S2 + S3), 3 * (3 * S1 + S2 + 2 * S3));
	const int32 Scale = (bSingleGroup ? 16 : Determinant) * 255;
	constexpr int32 Mask = (1 << Bits) - 1;
	const int32 LowerA = FMath::Clamp(Targets.A * Mask / Scale, 0, Mask - 1);
	const int32 LowerB = FMath::Clamp(Targets.B * Mask / Scale, 0, Mask - 1);

	// For fixed selectors each component is independent. Try the four
	// neighboring code pairs with exact bit expansion and truncation.
	int32 BestError = MAX_int32;
	FEndpoints Best = {};
	for (int32 Pair = 0; Pair < 4; ++Pair)
	{
		const int32 CodeA = LowerA + (Pair & 1);
		const int32 CodeB = LowerB + (Pair >> 1);
		const int32 A = Expand<Bits>(CodeA);
		const int32 B = Expand<Bits>(CodeB);
		const int32 C = (2 * A + B) / 3;
		const int32 D = (A + 2 * B) / 3;
		const int32 Error = bSingleGroup ? Residual(16, Sum, C)
		                                 : Residual(Groups[0].Count, S0, A) + Residual(Groups[1].Count, S1, B) +
		                                       Residual(Groups[2].Count, S2, C) + Residual(Groups[3].Count, S3, D);
		if (Error < BestError)
		{
			Best = {CodeA, CodeB};
			BestError = Error;
		}
	}
	return Best;
}

FEndpoints FitColor(const FColor* Colors, uint32 Indices, bool bSolid)
{
	FCluster Groups[4] = {};
	if (bSolid)
	{
		Groups[0] = {16, 16 * Colors[0].R, 16 * Colors[0].G, 16 * Colors[0].B};
	}
	else
	{
		for (int32 I = 0; I < 16; ++I)
		{
			FCluster& Group = Groups[(Indices >> (2 * I)) & 3];
			++Group.Count;
			Group.R += Colors[I].R;
			Group.G += Colors[I].G;
			Group.B += Colors[I].B;
		}
	}

	// Selector weights in thirds are (3,0), (0,3), (2,1), (1,2).
	const FNormalMatrix Matrix = {9 * Groups[0].Count + 4 * Groups[2].Count + Groups[3].Count,
	                              2 * (Groups[2].Count + Groups[3].Count),
	                              9 * Groups[1].Count + Groups[2].Count + 4 * Groups[3].Count};
	const FEndpoints R = FitComponent<5>(Groups, &FCluster::R, Matrix);
	const FEndpoints G = FitComponent<6>(Groups, &FCluster::G, Matrix);
	const FEndpoints B = FitComponent<5>(Groups, &FCluster::B, Matrix);
	return FourColorOrder((R.A << 11) | (G.A << 5) | B.A, (R.B << 11) | (G.B << 5) | B.B);
}

template <bool bSixValues> FBlock ScoreChannel(const int32* Samples, FEndpoints Codes)
{
	// Keep the decoded palette in ascending order. The midpoint search
	// also handles repeated values on ramps narrower than seven bytes.
	constexpr int32 Steps = bSixValues ? 5 : 7;
	constexpr int32 Offset = bSixValues ? 1 : 0;
	const int32 Low = bSixValues ? Codes.A : Codes.B;
	const int32 High = bSixValues ? Codes.B : Codes.A;
	int32 Palette[8];
	Palette[0] = 0;
	Palette[7] = 255;
	for (int32 I = 0; I <= Steps; ++I)
	{
		Palette[Offset + I] = ((Steps - I) * Low + I * High) / Steps;
	}
	constexpr uint8 SixSelectors[] = {6, 0, 2, 3, 4, 5, 1, 7};
	constexpr uint8 EightSelectors[] = {1, 7, 6, 5, 4, 3, 2, 0};
	const uint8* Selectors = bSixValues ? SixSelectors : EightSelectors;
	uint64 Block = Codes.A | (Codes.B << 8);
	int32 Error = 0;
	for (int32 I = 0; I < 16; ++I)
	{
		const int32 Twice = 2 * Samples[I];
		int32 Index = Twice > Palette[3] + Palette[4] ? 4 : 0;
		Index += Twice > Palette[Index + 1] + Palette[Index + 2] ? 2 : 0;
		Index += Twice > Palette[Index] + Palette[Index + 1] ? 1 : 0;
		Error += FMath::Square(Samples[I] - Palette[Index]);
		Block |= static_cast<uint64>(Selectors[Index]) << (16 + 3 * I);
	}
	return {Block, Error};
}

template <bool bSixValues> FBlock FitChannel(const int32* Samples, FEndpoints Codes)
{
	constexpr int32 Steps = bSixValues ? 5 : 7;
	FBlock Best = ScoreChannel<bSixValues>(Samples, Codes);
	for (int32 Pass = 0; Pass < 2 && Best.Error != 0; ++Pass)
	{
		FNormalMatrix Matrix = {};
		int32 TargetA = 0;
		int32 TargetB = 0;
		for (int32 I = 0; I < 16; ++I)
		{
			const int32 Index = static_cast<int32>((Best.Bits >> (16 + 3 * I)) & 7);
			if (bSixValues && Index >= 6)
			{
				// The fixed black and white entries have no endpoint weight.
				continue;
			}
			const int32 B = Index < 2 ? Index * Steps : Index - 1;
			const int32 A = Steps - B;
			// Target the middle of the decoder's truncation interval
			// for interpolated entries. Endpoints decode exactly.
			const int32 Target = Steps * Samples[I] + (Index >= 2 ? Steps / 2 : 0);
			Matrix.AA += A * A;
			Matrix.AB += A * B;
			Matrix.BB += B * B;
			TargetA += A * Target;
			TargetB += B * Target;
		}
		const int32 Scale = Matrix.Determinant();
		if (Scale == 0)
		{
			break;
		}
		const FEndpoints Terms = Matrix.Numerators(TargetA, TargetB);
		const int32 A = FMath::Clamp((Terms.A + Scale / 2) / Scale, 0, 255);
		const int32 B = FMath::Clamp((Terms.B + Scale / 2) / Scale, 0, 255);
		if ((A == Codes.A && B == Codes.B) || ((A <= B) != bSixValues))
		{
			break;
		}
		Codes = {A, B};
		const FBlock Candidate = ScoreChannel<bSixValues>(Samples, Codes);
		if (Candidate.Error >= Best.Error)
		{
			break;
		}
		Best = Candidate;
	}
	return Best;
}
} // namespace BC

void EncodeColor(const FColor* Colors, uint8* Output)
{
	// Preserve the farthest pair as the baseline, including gradients
	// whose components vary in opposite directions.
	const FColor First = BC::Farthest(Colors, Colors[0]);
	const bool bSolid = BC::Distance(First, Colors[0]) == 0;
	const FColor Last = bSolid ? First : BC::Farthest(Colors, First);
	BC::FEndpoints Codes = BC::FourColorOrder(BC::Pack565(First), BC::Pack565(Last));
	BC::FBlock Best = BC::ScoreColor(Colors, Codes, bSolid);
	const int32 Passes = bSolid ? 1 : 2;
	for (int32 Pass = 0; Pass < Passes && Best.Error != 0; ++Pass)
	{
		const BC::FEndpoints Fit = BC::FitColor(Colors, static_cast<uint32>(Best.Bits >> 32), bSolid);
		if (Fit.A == Codes.A && Fit.B == Codes.B)
		{
			break;
		}
		const BC::FBlock Candidate = BC::ScoreColor(Colors, Fit, bSolid);
		if (Candidate.Error >= Best.Error)
		{
			break;
		}
		Best = Candidate;
		Codes = Fit;
	}
	BC::StoreBlock(Best.Bits, Output);
}

void EncodeChannel(const FColor* Colors, uint8 FColor::*Channel, uint8* Output)
{
	int32 Samples[16];
	int32 Low = 255;
	int32 High = 0;
	int32 InnerLow = 255;
	int32 InnerHigh = 0;
	for (int32 I = 0; I < 16; ++I)
	{
		const int32 Sample = Colors[I].*Channel;
		Samples[I] = Sample;
		Low = FMath::Min(Low, Sample);
		High = FMath::Max(High, Sample);
		if (Sample > 0 && Sample < 255)
		{
			InnerLow = FMath::Min(InnerLow, Sample);
			InnerHigh = FMath::Max(InnerHigh, Sample);
		}
	}
	if (Low == High)
	{
		BC::StoreBlock(Low | (High << 8), Output);
		return;
	}

	// The original min/max endpoints represent any binary mask exactly.
	// A nonzero error implies at least one sample strictly inside 0..255.
	BC::FBlock Best = BC::FitChannel<false>(Samples, {High, Low});
	if (Best.Error != 0)
	{
		const BC::FBlock Six = BC::FitChannel<true>(Samples, {InnerLow, InnerHigh});
		if (Six.Error < Best.Error)
		{
			Best = Six;
		}
	}
	BC::StoreBlock(Best.Bits, Output);
}
} // namespace ModContent::Texture::Blocks
