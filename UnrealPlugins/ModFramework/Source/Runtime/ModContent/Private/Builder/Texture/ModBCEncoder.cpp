// Copyright (c) 2026 Nelaric Contributors
/** @file ModBCEncoder.cpp
 * @brief Fits BC endpoints and selects indices in decoded byte space.
 * @details Each worker keeps its candidates and fit statistics on the
 * stack. Integer arithmetic gives equal scores the same tie break on
 * every target. Projected clusters supply additional RGB palettes.
 * Channel fits use an explicit search around the fitted endpoints.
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

template <bool bMidpoint> int32 Interpolate(int32 A, int32 B)
{
	return bMidpoint ? (A + B) / 2 : (2 * A + B) / 3;
}

template <bool bMidpoint> FColor Interpolate(FColor A, FColor B)
{
	return FColor(Interpolate<bMidpoint>(A.R, B.R), Interpolate<bMidpoint>(A.G, B.G), Interpolate<bMidpoint>(A.B, B.B));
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

template <bool bMidpoint> FBlock ScoreColor(const FColor* Colors, FEndpoints Codes, bool bSolid)
{
	const FColor A = Unpack565(Codes.A);
	const FColor B = Unpack565(Codes.B);
	const FColor C = Interpolate<bMidpoint>(A, B);
	const FColor D = Interpolate<bMidpoint>(B, A);
	const int32 Count = bSolid ? 1 : 16;
	uint32 Indices = 0;
	int32 Error = 0;
	for (int32 I = 0; I < Count; ++I)
	{
		// A selector in the low two bits makes ties favor earlier entries.
		const FColor Pixel = Colors[I];
		const int32 End = FMath::Min(Distance(Pixel, A) * 4, Distance(Pixel, B) * 4 + 1);
		// Selector three would be transparent in BC1 midpoint mode.
		int32 Mid = Distance(Pixel, C) * 4 + 2;
		if (!bMidpoint)
		{
			Mid = FMath::Min(Mid, Distance(Pixel, D) * 4 + 3);
		}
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

	void Add(FColor Pixel)
	{
		++Count;
		R += Pixel.R;
		G += Pixel.G;
		B += Pixel.B;
	}
};

// The sum of squared samples cancels between candidates.
int32 Residual(int32 Count, int32 Sum, int32 Decoded)
{
	return (Count * Decoded - 2 * Sum) * Decoded;
}

template <int32 Bits, bool bMidpoint>
FEndpoints FitComponent(const FCluster* Groups, int32 FCluster::*Component, FNormalMatrix Matrix)
{
	const int32 S0 = Groups[0].*Component;
	const int32 S1 = Groups[1].*Component;
	const int32 S2 = Groups[2].*Component;
	const int32 S3 = Groups[3].*Component;
	const int32 Sum = S0 + S1 + S2 + S3;
	const int32 Determinant = Matrix.Determinant();
	const bool bSingleGroup = Determinant == 0;
	// A singular fit has one occupied entry. Bracket its mean and
	// target selector two across all components. In midpoint mode
	// group three is always empty.
	constexpr int32 Steps = bMidpoint ? 2 : 3;
	const FEndpoints Targets = bSingleGroup ? FEndpoints{Sum, Sum}
	                                        : Matrix.Numerators(Steps * (Steps * S0 + (Steps - 1) * S2 + S3),
	                                                            Steps * (Steps * S1 + S2 + (Steps - 1) * S3));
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
		const int32 C = Interpolate<bMidpoint>(A, B);
		const int32 D = Interpolate<bMidpoint>(B, A);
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

template <bool bMidpoint> FEndpoints FitGroups(const FCluster* Groups)
{
	// Thirds use (3,0), (0,3), (2,1), (1,2). Halves use
	// (2,0), (0,2), (1,1), leaving the last group empty.
	constexpr int32 Steps = bMidpoint ? 2 : 3;
	constexpr int32 Mix = Steps - 1;
	const FNormalMatrix Matrix = {Steps * Steps * Groups[0].Count + Mix * Mix * Groups[2].Count + Groups[3].Count,
	                              Mix * (Groups[2].Count + Groups[3].Count),
	                              Steps * Steps * Groups[1].Count + Groups[2].Count + Mix * Mix * Groups[3].Count};
	const FEndpoints R = FitComponent<5, bMidpoint>(Groups, &FCluster::R, Matrix);
	const FEndpoints G = FitComponent<6, bMidpoint>(Groups, &FCluster::G, Matrix);
	const FEndpoints B = FitComponent<5, bMidpoint>(Groups, &FCluster::B, Matrix);
	const int32 ACode = (R.A << 11) | (G.A << 5) | B.A;
	const int32 BCode = (R.B << 11) | (G.B << 5) | B.B;
	if (bMidpoint)
	{
		return {FMath::Min(ACode, BCode), FMath::Max(ACode, BCode)};
	}
	return FourColorOrder(ACode, BCode);
}

template <bool bMidpoint> bool TryGroups(const FColor* Colors, const FCluster* Groups, bool bSolid, FBlock& Best)
{
	const FEndpoints Fit = FitGroups<bMidpoint>(Groups);
	const uint32 Pair = static_cast<uint32>(Fit.A) | (static_cast<uint32>(Fit.B) << 16);
	if (Pair == static_cast<uint32>(Best.Bits))
	{
		return false;
	}
	const FBlock Candidate = ScoreColor<bMidpoint>(Colors, Fit, bSolid);
	if (Candidate.Error >= Best.Error)
	{
		return false;
	}
	Best = Candidate;
	return true;
}

template <bool bMidpoint> bool RefineColor(const FColor* Colors, FBlock& Best)
{
	FCluster Groups[4] = {};
	const uint32 Indices = static_cast<uint32>(Best.Bits >> 32);
	for (int32 I = 0; I < 16; ++I)
	{
		Groups[(Indices >> (2 * I)) & 3].Add(Colors[I]);
	}
	return TryGroups<bMidpoint>(Colors, Groups, false, Best);
}

/// Integer direction through the block's RGB samples.
struct FAxis
{
	int32 R, G, B;

	int32 Project(FColor Color) const
	{
		return Color.R * R + Color.G * G + Color.B * B;
	}
};

// One covariance power iteration reduces the influence of isolated
// extrema. Center after summing, using 64 bits for the product of sums.
FAxis PrincipalAxis(const FColor* Colors, FColor First, FColor Last)
{
	const FAxis Chord{First.R - Last.R, First.G - Last.G, First.B - Last.B};
	FAxis Axis{};
	FCluster Sum{};
	int32 Total = 0;
	for (int32 I = 0; I < 16; ++I)
	{
		const FColor Color = Colors[I];
		const int32 Projection = Chord.Project(Color);
		Sum.Add(Color);
		Total += Projection;
		// Each component is bounded by 16 * 3 * 255^3.
		Axis.R += Color.R * Projection;
		Axis.G += Color.G * Projection;
		Axis.B += Color.B * Projection;
	}
	Axis.R -= static_cast<int32>(int64(Sum.R) * Total / 16);
	Axis.G -= static_cast<int32>(int64(Sum.G) * Total / 16);
	Axis.B -= static_cast<int32>(int64(Sum.B) * Total / 16);

	// Bound the next projections by using at most eight bits per axis.
	const int32 Peak = FMath::Max(FMath::Abs(Axis.R), FMath::Max(FMath::Abs(Axis.G), FMath::Abs(Axis.B)));
	const int32 Scale = 1 + Peak / 256;
	return {Axis.R / Scale, Axis.G / Scale, Axis.B / Scale};
}

void FitProjected(const FColor* Colors, FColor First, FColor Last, bool bAllowMidpoint, FBlock& Best)
{
	const FAxis Axis = PrincipalAxis(Colors, First, Last);
	int32 Positions[16];
	int32 Low = Axis.Project(First);
	int32 High = Low;
	for (int32 I = 0; I < 16; ++I)
	{
		Positions[I] = Axis.Project(Colors[I]);
		Low = FMath::Min(Low, Positions[I]);
		High = FMath::Max(High, Positions[I]);
	}
	const int32 Span = High - Low;
	if (!Span)
	{
		return;
	}

	// Uniform bins seed inset endpoints. Unlike nearest-palette
	// assignment, each end bin gets a full share of a smooth ramp.
	FCluster Thirds[4]{};
	FCluster Halves[4]{};
	constexpr int32 FourSelectors[] = {0, 2, 3, 1};
	constexpr int32 ThreeSelectors[] = {0, 2, 1};
	for (int32 I = 0; I < 16; ++I)
	{
		const int32 X = Positions[I] - Low;
		const int32 Bin = (4 * X > Span) + (2 * X > Span) + (4 * X > 3 * Span);
		Thirds[FourSelectors[Bin]].Add(Colors[I]);
		if (bAllowMidpoint)
		{
			const int32 Group = (3 * X > Span) + (3 * X > 2 * Span);
			Halves[ThreeSelectors[Group]].Add(Colors[I]);
		}
	}
	if (TryGroups<false>(Colors, Thirds, false, Best) && Best.Error)
	{
		RefineColor<false>(Colors, Best);
	}
	if (bAllowMidpoint && Best.Error)
	{
		if (TryGroups<true>(Colors, Halves, false, Best) && Best.Error)
		{
			RefineColor<true>(Colors, Best);
		}
	}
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

// Moving one endpoint by one unit can change several truncated palette
// entries at once. Score both neighbors of each fitted endpoint.
template <bool bSixValues> void RefineChannel(const int32* Samples, FBlock& Best)
{
	for (int32 Coordinate = 0; Coordinate < 2 && Best.Error; ++Coordinate)
	{
		const FEndpoints Base{static_cast<uint8>(Best.Bits), static_cast<uint8>(Best.Bits >> 8)};
		for (int32 Delta : {-1, 1})
		{
			FEndpoints Codes = Base;
			int32& Value = Coordinate ? Codes.B : Codes.A;
			Value += Delta;
			if (Value < 0 || Value > 255 || (Codes.A <= Codes.B) != bSixValues)
			{
				continue;
			}
			const FBlock Candidate = ScoreChannel<bSixValues>(Samples, Codes);
			if (Candidate.Error < Best.Error)
			{
				Best = Candidate;
			}
		}
	}
}
} // namespace BC

void EncodeColor(const FColor* Colors, bool bAllowMidpoint, uint8* Output)
{
	// Keep the original farthest-pair fit as a baseline. A projected
	// fit can only replace it after reducing the decoded error.
	const FColor First = BC::Farthest(Colors, Colors[0]);
	const bool bSolid = BC::Distance(First, Colors[0]) == 0;
	const FColor Last = bSolid ? First : BC::Farthest(Colors, First);
	const BC::FEndpoints Codes = BC::FourColorOrder(BC::Pack565(First), BC::Pack565(Last));
	BC::FBlock Best = BC::ScoreColor<false>(Colors, Codes, bSolid);
	if (bSolid && Best.Error)
	{
		BC::FCluster Groups[4]{};
		Groups[0] = {16, 16 * First.R, 16 * First.G, 16 * First.B};
		BC::TryGroups<false>(Colors, Groups, true, Best);
		if (bAllowMidpoint && Best.Error)
		{
			BC::TryGroups<true>(Colors, Groups, true, Best);
		}
	}
	else if (Best.Error)
	{
		for (int32 Pass = 0; Pass < 2 && Best.Error; ++Pass)
		{
			if (!BC::RefineColor<false>(Colors, Best))
			{
				break;
			}
		}
		if (Best.Error)
		{
			BC::FitProjected(Colors, First, Last, bAllowMidpoint, Best);
		}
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

	// Eight equal-width intervals place the endpoints half a bin
	// inside the range. This also changes the selector partition.
	const int32 Inset = (High - Low + 8) / 16;
	if (Best.Error && Inset > 0)
	{
		const BC::FBlock Interior = BC::FitChannel<false>(Samples, {High - Inset, Low + Inset});
		if (Interior.Error < Best.Error)
		{
			Best = Interior;
		}
	}
	if (Best.Error)
	{
		if (static_cast<uint8>(Best.Bits) <= static_cast<uint8>(Best.Bits >> 8))
		{
			BC::RefineChannel<true>(Samples, Best);
		}
		else
		{
			BC::RefineChannel<false>(Samples, Best);
		}
	}
	BC::StoreBlock(Best.Bits, Output);
}
} // namespace ModContent::Texture::Blocks
