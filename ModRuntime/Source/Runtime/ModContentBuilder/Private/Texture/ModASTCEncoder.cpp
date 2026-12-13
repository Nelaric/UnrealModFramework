// Copyright (c) 2026 Nelaric Contributors
/** @file ModASTCEncoder.cpp
 * @brief Fits direct LDR endpoints and texel weights to ASTC 4x4 blocks.
 * @details A second weight plane can preserve an independent mask or
 * normal component. Each candidate is scored after endpoint quantization
 * and weight interpolation.
 */
#include "ModASTCEncoder.h"

#include "Math/UnrealMathUtility.h"

namespace ModContent::Texture::Blocks
{
/// Fixed-footprint ASTC fitting and bit packing shared by all target CPUs.
namespace ASTC
{
/// Four signed components in logical RGBA order, independent of byte layout.
struct FPixel
{
	int32 V[4];
};

/// Samples and sufficient statistics shared by all endpoint fits.
struct FBlock
{
	FPixel Pixels[16];
	FPixel Sum;
};

/// Endpoint order is fixed only after both weight planes have been fitted.
struct FEndpoints
{
	FPixel Low;
	FPixel High;
};

/// One decoded endpoint pair and the selected weight indices for its plane.
struct FPlane
{
	FEndpoints Ends;
	int32 Error;
	uint8 Index[16];
};

/// Unquantized weights for four and eight levels, respectively.
constexpr int32 FourWeights[] = {0, 21, 43, 64};
constexpr int32 EightWeights[] = {0, 9, 18, 27, 37, 46, 55, 64};

// A dual plane occupies 64 weight bits and two component selector bits.
// Eight direct endpoints have 45 bits left, enough for QUANT_48.
// The low bit selects a reflection about the center of the byte range.
struct FQuantized
{
	int32 Value;
	uint32 Bits;
	uint32 Trit;
};

FQuantized Quantize(int32 Value)
{
	const bool bReflect = Value > 127;
	const int32 Magnitude = bReflect ? 255 - Value : Value;
	// Unquantized level i is floor((65 * (i / 3) + 22 * (i % 3)) / 4).
	constexpr int32 Levels[] = {0,  5,  11, 16, 21, 27, 32, 38,  43,  48,  54,  59,
	                            65, 70, 76, 81, 86, 92, 97, 103, 108, 113, 119, 124};
	uint32 Level = static_cast<uint32>(Magnitude * 12 / 65);
	if (Level < 23 && Magnitude * 2 > Levels[Level] + Levels[Level + 1])
	{
		++Level;
	}
	return {bReflect ? 255 - Levels[Level] : Levels[Level], (Level / 3) * 2 + (bReflect ? 1u : 0u), Level % 3};
}

int32 Interpolate(int32 Low, int32 High, int32 Weight)
{
	// Interpolate the replicated 16-bit LDR endpoints before rounding
	// the result back to the eight-bit comparison domain.
	const int32 Value = ((Low * (64 - Weight) + High * Weight) * 257 + 32) >> 6;
	return (Value * 255 + 32768) >> 16;
}

// A scalar plane always uses the fourth lane. The caller moves an
// independent normal component there before fitting that plane.
template <int32 Channels, bool bSplit> struct TFitter
{
	static constexpr int32 Begin = Channels == 1 ? 3 : 0;
	static constexpr int32 End = Begin + Channels;
	static constexpr int32 Count = Channels == 3 && !bSplit ? 8 : 4;

	static int32 Weight(int32 Index)
	{
		return Count == 8 ? EightWeights[Index] : FourWeights[Index];
	}

	static int32 Distance(const FPixel& A, const FPixel& B)
	{
		int32 Error = 0;
		for (int32 C = Begin; C < End; ++C)
		{
			Error += FMath::Square(A.V[C] - B.V[C]);
		}
		return Error;
	}

	static FPixel Farthest(const FBlock& Block, const FPixel& From)
	{
		int32 Best = 0;
		int32 MaxError = 0;
		for (int32 I = 0; I < 16; ++I)
		{
			const int32 Error = Distance(Block.Pixels[I], From);
			if (Error > MaxError)
			{
				Best = I;
				MaxError = Error;
			}
		}
		return Block.Pixels[Best];
	}

	// Refine the initial chord by one covariance power iteration. Scale the
	// resulting axis to a byte-sized range before projecting the extrema.
	static FEndpoints Centered(const FBlock& Block, const FEndpoints& Seed)
	{
		FPixel Mean = {};
		FPixel Axis = {};
		for (int32 C = Begin; C < End; ++C)
		{
			Mean.V[C] = (Block.Sum.V[C] + 8) / 16;
		}
		for (const FPixel& Pixel : Block.Pixels)
		{
			int32 Projection = 0;
			for (int32 C = Begin; C < End; ++C)
			{
				Projection += (Pixel.V[C] - Mean.V[C]) * (Seed.High.V[C] - Seed.Low.V[C]);
			}
			for (int32 C = Begin; C < End; ++C)
			{
				Axis.V[C] += Projection * (Pixel.V[C] - Mean.V[C]);
			}
		}
		int32 MaxComponent = 0;
		for (int32 C = Begin; C < End; ++C)
		{
			MaxComponent = FMath::Max(MaxComponent, FMath::Abs(Axis.V[C]));
		}
		if (MaxComponent == 0)
		{
			return Seed;
		}
		const int32 Scale = (MaxComponent + 254) / 255;
		int32 LengthSquared = 0;
		for (int32 C = Begin; C < End; ++C)
		{
			Axis.V[C] /= Scale;
			LengthSquared += FMath::Square(Axis.V[C]);
		}
		int32 Low = 0;
		int32 High = 0;
		for (const FPixel& Pixel : Block.Pixels)
		{
			int32 Projection = 0;
			for (int32 C = Begin; C < End; ++C)
			{
				Projection += (Pixel.V[C] - Mean.V[C]) * Axis.V[C];
			}
			Low = FMath::Min(Low, Projection);
			High = FMath::Max(High, Projection);
		}
		FEndpoints Result = {};
		for (int32 C = Begin; C < End; ++C)
		{
			const int32 Bias = Mean.V[C] * LengthSquared + LengthSquared / 2;
			Result.Low.V[C] = FMath::Clamp((Bias + Low * Axis.V[C]) / LengthSquared, 0, 255);
			Result.High.V[C] = FMath::Clamp((Bias + High * Axis.V[C]) / LengthSquared, 0, 255);
		}
		return Result;
	}

	// Solve the two-variable normal equations for fixed decoded weights.
	// At a byte boundary, solve again for the remaining free endpoint.
	static FEndpoints Refine(const FBlock& Block, const FPlane& Plane)
	{
		int32 SumW = 0;
		int32 SumWW = 0;
		FPixel SumWX = {};
		for (int32 I = 0; I < 16; ++I)
		{
			const int32 W = Weight(Plane.Index[I]);
			SumW += W;
			SumWW += W * W;
			for (int32 C = Begin; C < End; ++C)
			{
				SumWX.V[C] += Block.Pixels[I].V[C] * W;
			}
		}
		const int32 Det = 16 * SumWW - SumW * SumW;
		if (Det == 0)
		{
			return Plane.Ends;
		}
		const int32 Cross = 64 * SumW - SumWW;
		const int32 SumInverseWW = 16 * 64 * 64 - 128 * SumW + SumWW;
		FEndpoints Result = Plane.Ends;
		for (int32 C = Begin; C < End; ++C)
		{
			const int32 Sum = Block.Sum.V[C];
			const int32 Weighted = SumWX.V[C];
			const int32 Low = SumWW * Sum - SumW * Weighted;
			const int32 High = Low + 64 * (16 * Weighted - SumW * Sum);
			int32 A = FMath::Clamp((Low + Det / 2) / Det, 0, 255);
			int32 B = FMath::Clamp((High + Det / 2) / Det, 0, 255);
			if (Low < 0 || Low > 255 * Det)
			{
				B = FMath::Clamp((64 * Weighted - Cross * A + SumWW / 2) / SumWW, 0, 255);
			}
			else if (High < 0 || High > 255 * Det)
			{
				A = FMath::Clamp((64 * (64 * Sum - Weighted) - Cross * B + SumInverseWW / 2) / SumInverseWW, 0, 255);
			}
			Result.Low.V[C] = A;
			Result.High.V[C] = B;
		}
		return Result;
	}

	// Exact palette distances include the original projected selector and
	// also account for the nonuniform step around the center of the range.
	static FPlane Score(const FBlock& Block, FEndpoints Ends)
	{
		FPixel Palette[Count];
		for (int32 C = Begin; C < End; ++C)
		{
			if constexpr (bSplit)
			{
				Ends.Low.V[C] = Quantize(Ends.Low.V[C]).Value;
				Ends.High.V[C] = Quantize(Ends.High.V[C]).Value;
			}
			for (int32 J = 0; J < Count; ++J)
			{
				Palette[J].V[C] = Interpolate(Ends.Low.V[C], Ends.High.V[C], Weight(J));
			}
		}
		FPlane Plane = {Ends, 0, {}};
		for (int32 I = 0; I < 16; ++I)
		{
			const FPixel& Pixel = Block.Pixels[I];
			int32 Error = Distance(Pixel, Palette[0]);
			int32 Selector = 0;
			for (int32 J = 1; J < Count; ++J)
			{
				const int32 Candidate = Distance(Pixel, Palette[J]);
				if (Candidate < Error)
				{
					Selector = J;
					Error = Candidate;
				}
			}
			Plane.Error += Error;
			Plane.Index[I] = static_cast<uint8>(Selector);
		}
		return Plane;
	}

	static FPlane Fit(const FBlock& Block)
	{
		const FPixel First = Farthest(Block, Block.Pixels[0]);
		const FEndpoints Initial = {First, Farthest(Block, First)};
		FPlane Best = Score(Block, Initial);
		if (Best.Error > 0 && Channels > 1)
		{
			const FPlane Other = Score(Block, Centered(Block, Initial));
			if (Other.Error < Best.Error)
			{
				Best = Other;
			}
		}
		for (int32 Pass = 0; Pass < 2 && Best.Error > 0; ++Pass)
		{
			const FPlane Other = Score(Block, Refine(Block, Best));
			if (Other.Error >= Best.Error)
			{
				break;
			}
			Best = Other;
		}
		return Best;
	}
};

// With two distinct binary alpha values, an exact single-plane mask must
// use the extreme weights. The two RGB means minimize its remaining error.
FPlane FitMask(const FBlock& Block)
{
	FPlane Plane = {};
	int32 Opaque = 0;
	for (int32 I = 0; I < 16; ++I)
	{
		const FPixel& Pixel = Block.Pixels[I];
		const bool bOpaque = Pixel.V[3] == 255;
		Plane.Index[I] = bOpaque ? 3 : 0;
		Opaque += bOpaque ? 1 : 0;
		FPixel& Sum = bOpaque ? Plane.Ends.High : Plane.Ends.Low;
		for (int32 C = 0; C < 3; ++C)
		{
			Sum.V[C] += Pixel.V[C];
		}
	}
	const int32 Transparent = 16 - Opaque;
	for (int32 C = 0; C < 3; ++C)
	{
		Plane.Ends.Low.V[C] = (Plane.Ends.Low.V[C] + Transparent / 2) / Transparent;
		Plane.Ends.High.V[C] = (Plane.Ends.High.V[C] + Opaque / 2) / Opaque;
	}
	Plane.Ends.High.V[3] = 255;
	for (int32 I = 0; I < 16; ++I)
	{
		Plane.Error += TFitter<3, false>::Distance(Block.Pixels[I], Plane.Index[I] ? Plane.Ends.High : Plane.Ends.Low);
	}
	return Plane;
}

// Direct endpoint modes switch to blue contraction for descending RGB
// sums. Reverse both endpoints and all selectors together in that case.
bool Descending(const FEndpoints& Ends)
{
	const FPixel& A = Ends.Low;
	const FPixel& B = Ends.High;
	return A.V[0] + A.V[1] + A.V[2] > B.V[0] + B.V[1] + B.V[2];
}

uint8 ReverseByte(uint8 Value)
{
	Value = ((Value & 0x55) << 1) | ((Value & 0xaa) >> 1);
	Value = ((Value & 0x33) << 2) | ((Value & 0xcc) >> 2);
	return static_cast<uint8>((Value >> 4) | (Value << 4));
}

void WriteWeights(uint64 Weights, int32 Bytes, bool bReverse, uint8* Output)
{
	if (bReverse)
	{
		Weights = ~Weights;
	}
	for (int32 I = 0; I < Bytes; ++I)
	{
		Output[15 - I] = ReverseByte(static_cast<uint8>(Weights >> (I * 8)));
	}
}

void WriteSingle(const FPlane& Plane, bool bAlpha, uint8* Output)
{
	const bool bReverse = Descending(Plane.Ends);
	const FPixel& A = bReverse ? Plane.Ends.High : Plane.Ends.Low;
	const FPixel& B = bReverse ? Plane.Ends.Low : Plane.Ends.High;
	const uint32 Header = bAlpha ? 0x42u | (12u << 13) : 0x53u | (8u << 13);
	Output[0] = static_cast<uint8>(Header);
	Output[1] = static_cast<uint8>(Header >> 8);
	Output[2] = static_cast<uint8>(Header >> 16);
	const int32 Channels = bAlpha ? 4 : 3;
	for (int32 C = 0; C < Channels; ++C)
	{
		Output[2 + 2 * C] |= static_cast<uint8>(A.V[C] << 1);
		Output[3 + 2 * C] = static_cast<uint8>((A.V[C] >> 7) | (B.V[C] << 1));
		Output[4 + 2 * C] = static_cast<uint8>(B.V[C] >> 7);
	}
	Output[3 + 2 * Channels] = 0;
	const int32 Bits = bAlpha ? 2 : 3;
	uint64 Weights = 0;
	for (int32 I = 0; I < 16; ++I)
	{
		Weights |= static_cast<uint64>(Plane.Index[I]) << (Bits * I);
	}
	WriteWeights(Weights, 2 * Bits, bReverse, Output);
}

// Encode five base-three digits into the ASTC integer sequence. A final
// partial group uses zero for its two missing high digits.
uint32 PackTrits(const FQuantized* Values)
{
	const uint32 A = Values[0].Trit;
	const uint32 B = Values[1].Trit;
	const uint32 C = Values[2].Trit;
	const uint32 D = Values[3].Trit;
	const uint32 E = Values[4].Trit;
	uint32 Low = A | (B << 2) | (C << 4);
	if (C == 2)
	{
		Low = B == 2 ? 12u | A : 3u | (A << 2) | (B << 4);
	}
	if (D == 2 && E == 2)
	{
		return 28u | (Low & 3u) | ((Low & 28u) << 3);
	}
	return Low | (E == 2 ? 96u | (D << 7) : (D << 5) | (E << 7));
}

void WriteSplit(const FPlane& Color, const FPlane& Scalar, int32 Component, uint8* Output)
{
	FEndpoints Ends = Color.Ends;
	Ends.Low.V[3] = Scalar.Ends.Low.V[3];
	Ends.High.V[3] = Scalar.Ends.High.V[3];
	if (Component != 3)
	{
		Swap(Ends.Low.V[Component], Ends.Low.V[3]);
		Swap(Ends.High.V[Component], Ends.High.V[3]);
	}
	const bool bReverse = Descending(Ends);
	const FPixel& A = bReverse ? Ends.High : Ends.Low;
	const FPixel& B = bReverse ? Ends.Low : Ends.High;
	FQuantized Codes[10] = {};
	for (int32 C = 0; C < 4; ++C)
	{
		Codes[2 * C] = Quantize(A.V[C]);
		Codes[2 * C + 1] = Quantize(B.V[C]);
	}
	uint64 Header = 0x442u | (12u << 13) | (static_cast<uint64>(Component) << 62);
	uint32 TritBits = PackTrits(Codes) | (PackTrits(Codes + 5) << 8);
	constexpr int32 Sizes[] = {2, 2, 1, 2, 1, 2, 2, 1};
	int32 Position = 17;
	for (int32 I = 0; I < 8; ++I)
	{
		const int32 Size = Sizes[I];
		const uint32 Group = TritBits & ((1u << Size) - 1);
		Header |= static_cast<uint64>(Codes[I].Bits | (Group << 4)) << Position;
		TritBits >>= Size;
		Position += 4 + Size;
	}
	for (int32 I = 0; I < 8; ++I)
	{
		Output[I] = static_cast<uint8>(Header >> (8 * I));
	}
	uint64 Weights = 0;
	for (int32 I = 0; I < 16; ++I)
	{
		Weights |= static_cast<uint64>(Color.Index[I] | (Scalar.Index[I] << 2)) << (4 * I);
	}
	WriteWeights(Weights, 8, bReverse, Output);
}

// For opaque normals and colors, try a second plane for the component
// with the largest residual. No particular normal channel is assumed.
int32 LargestResidual(const FBlock& Block, const FPlane& Plane, bool bAlpha)
{
	int32 Error[3] = {};
	for (int32 I = 0; I < 16; ++I)
	{
		const int32 W = bAlpha ? FourWeights[Plane.Index[I]] : EightWeights[Plane.Index[I]];
		for (int32 C = 0; C < 3; ++C)
		{
			const int32 Value = Interpolate(Plane.Ends.Low.V[C], Plane.Ends.High.V[C], W);
			Error[C] += FMath::Square(Block.Pixels[I].V[C] - Value);
		}
	}
	const int32 Larger = Error[0] >= Error[1] ? 0 : 1;
	return Error[Larger] >= Error[2] ? Larger : 2;
}
} // namespace ASTC

bool TryEncodeNormalLine(const FColor* Colors, bool bDxt5Normals, int32 Limit, uint8* Output)
{
	// One common weight leaves room for full precision endpoints.
	// This handles nearly flat normals and correlated XY ramps.
	ASTC::FBlock Block = {};
	for (int32 I = 0; I < 16; ++I)
	{
		Block.Pixels[I] = {{Colors[I].R, Colors[I].G, 255, 255}};
		Block.Sum.V[0] += Colors[I].R;
		Block.Sum.V[1] += Colors[I].G;
	}
	ASTC::FPlane Plane = ASTC::TFitter<2, false>::Fit(Block);
	if (Plane.Error >= Limit)
	{
		return false;
	}
	for (ASTC::FPixel* Endpoint : {&Plane.Ends.Low, &Plane.Ends.High})
	{
		Endpoint->V[2] = 255;
		Endpoint->V[3] = Endpoint->V[bDxt5Normals ? 0 : 1];
		if (bDxt5Normals)
		{
			Endpoint->V[0] = 255;
		}
	}
	ASTC::WriteSingle(Plane, true, Output);
	return true;
}

void EncodeAstc(const FColor* Colors, bool bAlpha, uint8* Output)
{
	ASTC::FBlock Block = {};
	bool bBinary = true;
	bool bConstantAlpha = true;
	for (int32 I = 0; I < 16; ++I)
	{
		const FColor& Color = Colors[I];
		const int32 Alpha = bAlpha ? Color.A : 255;
		Block.Pixels[I] = {{Color.R, Color.G, Color.B, Alpha}};
		bBinary = bBinary && (Alpha == 0 || Alpha == 255);
		bConstantAlpha = bConstantAlpha && Alpha == Block.Pixels[0].V[3];
		for (int32 C = 0; C < 4; ++C)
		{
			Block.Sum.V[C] += Block.Pixels[I].V[C];
		}
	}
	bool bUseAlpha = bAlpha;
	ASTC::FPlane Best = bAlpha ? ASTC::TFitter<4, false>::Fit(Block) : ASTC::TFitter<3, false>::Fit(Block);
	const bool bOpaque = Block.Sum.V[3] == 16 * 255;
	if (bOpaque && bAlpha && Best.Error > 0)
	{
		const ASTC::FPlane RGB = ASTC::TFitter<3, false>::Fit(Block);
		if (RGB.Error < Best.Error)
		{
			Best = RGB;
			bUseAlpha = false;
		}
	}
	if (bBinary && !bConstantAlpha && Best.Error > 0)
	{
		Best = ASTC::FitMask(Block);
	}
	// Preserve exact constant alpha and avoid spending a second plane on
	// opaque blocks already within two byte values RMS per component.
	if ((!bConstantAlpha && Best.Error > 0) || (bOpaque && Best.Error > 16 * 3 * 4))
	{
		const int32 Component = bOpaque ? ASTC::LargestResidual(Block, Best, bUseAlpha) : 3;
		if (Component != 3)
		{
			for (ASTC::FPixel& Pixel : Block.Pixels)
			{
				Swap(Pixel.V[Component], Pixel.V[3]);
			}
			Swap(Block.Sum.V[Component], Block.Sum.V[3]);
		}
		const ASTC::FPlane RGB = ASTC::TFitter<3, true>::Fit(Block);
		const ASTC::FPlane Scalar = ASTC::TFitter<1, true>::Fit(Block);
		if (RGB.Error + Scalar.Error < Best.Error)
		{
			ASTC::WriteSplit(RGB, Scalar, Component, Output);
			return;
		}
	}
	ASTC::WriteSingle(Best, bUseAlpha, Output);
}
} // namespace ModContent::Texture::Blocks
