// Copyright (c) 2026 Nelaric Contributors
/** @file ModBC7Encoder.cpp
 * @brief Fits single-subset BC7 blocks with integer arithmetic.
 * @details Mode 6 offers sixteen positions on one RGBA line. Mode 5
 * offers four positions on each of two independently indexed lines.
 * Mode 4 trades endpoint precision for eight positions on one line.
 * Score all candidates using the bytes the GPU reconstructs.
 */
#include "ModBC7Encoder.h"

#include "Math/UnrealMathUtility.h"
#include "Templates/UnrealTemplate.h"

namespace ModContent::Texture::Blocks
{
/// BC7 endpoint fitting, index selection and little-endian packing.
namespace BC7
{
/// Logical RGBA components or signed intermediate values.
struct FPixel
{
	int32 V[4];
};

/// Per-block statistics shared by all candidate fits.
struct FBlock
{
	FPixel Pixels[16];
	FPixel Min = {{255, 255, 255, 255}};
	FPixel Max = {};
	FPixel Sum = {};
	bool bBinaryAlpha = true;

	FBlock(const FColor* Colors, bool bAlpha)
	{
		for (int32 I = 0; I < 16; ++I)
		{
			const FColor& Color = Colors[I];
			const int32 Alpha = bAlpha ? Color.A : 255;
			bBinaryAlpha = bBinaryAlpha && (Alpha == 0 || Alpha == 255);
			Pixels[I] = {{Color.R, Color.G, Color.B, Alpha}};
			for (int32 C = 0; C < 4; ++C)
			{
				const int32 Value = Pixels[I].V[C];
				Min.V[C] = FMath::Min(Min.V[C], Value);
				Max.V[C] = FMath::Max(Max.V[C], Value);
				Sum.V[C] += Value;
			}
		}
	}

	// The BC7 decoder swaps alpha with one RGB lane after interpolation.
	// Applying the same swap to the source gives the encoder's input.
	void Rotate(int32 Channel)
	{
		for (FPixel& Pixel : Pixels)
		{
			Swap(Pixel.V[Channel], Pixel.V[3]);
		}
		Swap(Min.V[Channel], Min.V[3]);
		Swap(Max.V[Channel], Max.V[3]);
		Swap(Sum.V[Channel], Sum.V[3]);
	}
};

/// Two reconstructed endpoints, selected indices and total squared error.
struct FPlane
{
	FPixel A = {};
	FPixel B = {};
	uint8 Indices[16] = {};
	int32 Error = 0;
};

constexpr int32 EightWeights[] = {0, 9, 18, 27, 37, 46, 55, 64};
constexpr int32 Weights5[] = {0, 21, 43, 64};
constexpr int32 Weights6[] = {0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64};

int32 Interpolate(int32 A, int32 B, int32 Weight)
{
	return (A * (64 - Weight) + B * Weight + 32) >> 6;
}

int32 Expand7(int32 Code)
{
	return (Code << 1) | (Code >> 6);
}

// A constant RGB value can fall between two expanded seven-bit codes.
// The 21/64 interpolant advances exactly one byte across either a two-
// or three-byte gap. Start at the code on the nearer side of the gap.
FPlane SolidRGB(const FPixel& Pixel)
{
	FPlane Plane;
	for (int32 C = 0; C < 3; ++C)
	{
		const int32 X = Pixel.V[C];
		const int32 Code = X >> 1;
		const int32 A = Expand7(Code);
		Plane.A.V[C] = A;
		Plane.B.V[C] = Expand7(Code + (X > A) - (X < A));
	}
	for (uint8& Index : Plane.Indices)
	{
		Index = 1;
	}
	return Plane;
}

// Mode 4 expands its five- and six-bit endpoints through bit replication.
template <int32 Bits> int32 QuantizeReplicated(int32 Target)
{
	constexpr int32 Limit = (1 << Bits) - 1;
	const int32 Code = (Target * Limit + 255 * 128) / (255 * 256);
	return (Code << (8 - Bits)) | (Code >> (2 * Bits - 8));
}

/// Each plane fits RGB, a separate scalar, or a joint RGBA vector.
template <int32 Channels, int32 Mode4Levels = 0> struct TFitter
{
	static constexpr int32 Begin = Channels == 1 ? 3 : 0;
	static constexpr int32 End = Begin + Channels;
	static_assert(!Mode4Levels || (Channels != 4 && (Mode4Levels == 4 || Mode4Levels == 8)));
	static constexpr int32 Count = Mode4Levels ? Mode4Levels : Channels == 4 ? 16 : 4;

	static int32 Weight(int32 Index)
	{
		return Count == 16 ? Weights6[Index] : Count == 8 ? EightWeights[Index] : Weights5[Index];
	}

	// Keep eight fractional bits through the fit. Only the final choice
	// of representable endpoints rounds a color to the BC7 grid.
	static FPixel Quantize(const FPixel& Target, const FBlock& Block)
	{
		FPixel Result = {};
		if constexpr (Mode4Levels != 0)
		{
			for (int32 C = Begin; C < End; ++C)
			{
				Result.V[C] = QuantizeReplicated < Channels == 1 ? 6 : 5 > (Target.V[C]);
			}
		}
		else if constexpr (Channels == 1)
		{
			Result.V[3] = (Target.V[3] + 128) >> 8;
		}
		else if constexpr (Channels == 3)
		{
			// Replicating bit 6 leaves a gap between 126 and 129.
			for (int32 C = 0; C < 3; ++C)
			{
				const int32 X = Target.V[C];
				const int32 Code = X < 255 * 128 ? FMath::Min(63, (X + 256) >> 9) : FMath::Max(64, X >> 9);
				Result.V[C] = Expand7(Code);
			}
		}
		else
		{
			// Mode 6 shares one low bit across the endpoint's four lanes.
			// Constant alpha fixes that bit, even for fully opaque blocks.
			FPixel Odd;
			int32 EvenError = 0;
			int32 OddError = 0;
			for (int32 C = 0; C < 4; ++C)
			{
				const int32 X = Target.V[C];
				Result.V[C] = FMath::Min(127, (X + 256) >> 9) * 2;
				Odd.V[C] = (X >> 9) * 2 + 1;
				EvenError += FMath::Square(Result.V[C] * 256 - X);
				OddError += FMath::Square(Odd.V[C] * 256 - X);
			}
			const bool bConstant = Block.Min.V[3] == Block.Max.V[3];
			if (bConstant ? (Block.Min.V[3] & 1) != 0 : OddError < EvenError)
			{
				Result = Odd;
			}
		}
		return Result;
	}

	static int32 Coordinate(int32 Mean, int32 Axis, int32 Projection, int32 LengthSquared)
	{
		const int64 Delta = int64(Axis) * Projection * 256 / LengthSquared;
		return FMath::Clamp(Mean * 256 + int32(Delta), 0, 255 * 256);
	}

	// Use one covariance iteration from the widest component. Rescale
	// the axis before taking dot products to keep those sums in int32.
	static void Seed(const FBlock& Block, int32 Widest, FPlane& Plane)
	{
		FPixel Mean = {};
		FPixel Axis = {};
		int32 Scale = 0;
		const int32 Center = (Block.Sum.V[Widest] + 8) / 16;
		for (int32 C = Begin; C < End; ++C)
		{
			Mean.V[C] = (Block.Sum.V[C] + 8) / 16;
			for (const FPixel& Pixel : Block.Pixels)
			{
				Axis.V[C] += (Pixel.V[C] - Mean.V[C]) * (Pixel.V[Widest] - Center);
			}
			Scale = FMath::Max(Scale, FMath::Abs(Axis.V[C]));
		}

		// A nonconstant widest channel has strictly positive variance.
		int32 LengthSquared = 0;
		for (int32 C = Begin; C < End; ++C)
		{
			Axis.V[C] = Axis.V[C] * 255 / Scale;
			LengthSquared += FMath::Square(Axis.V[C]);
		}
		int32 Low = MAX_int32;
		int32 High = -MAX_int32;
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
		FPixel A = {};
		FPixel B = {};
		for (int32 C = Begin; C < End; ++C)
		{
			A.V[C] = Coordinate(Mean.V[C], Axis.V[C], Low, LengthSquared);
			B.V[C] = Coordinate(Mean.V[C], Axis.V[C], High, LengthSquared);
		}
		Plane.A = Quantize(A, Block);
		Plane.B = Quantize(B, Block);
	}

	static void Assign(const FBlock& Block, FPlane& Plane)
	{
		FPixel Palette[Count];
		for (int32 Index = 0; Index < Count; ++Index)
		{
			for (int32 C = Begin; C < End; ++C)
			{
				Palette[Index].V[C] = Interpolate(Plane.A.V[C], Plane.B.V[C], Weight(Index));
			}
		}
		Plane.Error = 0;
		for (int32 I = 0; I < 16; ++I)
		{
			// The low bits break ties in favor of the smaller index.
			int32 Best = MAX_int32;
			for (int32 Index = 0; Index < Count; ++Index)
			{
				int32 Error = 0;
				for (int32 C = Begin; C < End; ++C)
				{
					Error += FMath::Square(Block.Pixels[I].V[C] - Palette[Index].V[C]);
				}
				Best = FMath::Min(Best, Error * Count + Index);
			}
			Plane.Indices[I] = uint8(Best % Count);
			Plane.Error += Best / Count;
		}
	}

	// Fit the line y = A + w * (B - A) / 64 for fixed indices.
	// All 16 weights lie in [0,64]. The normal equations fit in int32,
	// with widening only for conversion to fixed-point coordinates.
	static bool Refine(const FBlock& Block, FPlane& Plane)
	{
		int32 Sum = 0;
		int32 Squared = 0;
		FPixel Weighted = {};
		for (int32 I = 0; I < 16; ++I)
		{
			const int32 W = Weight(Plane.Indices[I]);
			Sum += W;
			Squared += W * W;
			for (int32 C = Begin; C < End; ++C)
			{
				Weighted.V[C] += W * Block.Pixels[I].V[C];
			}
		}
		const int32 Det = 16 * Squared - Sum * Sum;
		if (!Det)
		{
			return false;
		}
		FPixel A = {};
		FPixel B = {};
		for (int32 C = Begin; C < End; ++C)
		{
			const int32 Start = Squared * Block.Sum.V[C] - Sum * Weighted.V[C];
			const int32 Delta = 16 * Weighted.V[C] - Sum * Block.Sum.V[C];
			A.V[C] = int32(int64(FMath::Clamp(Start, 0, Det * 255)) * 256 / Det);
			B.V[C] = int32(int64(FMath::Clamp(Start + 64 * Delta, 0, Det * 255)) * 256 / Det);
		}
		FPlane Next;
		Next.A = Quantize(A, Block);
		Next.B = Quantize(B, Block);
		bool bSame = true;
		for (int32 C = Begin; C < End; ++C)
		{
			bSame = bSame && Plane.A.V[C] == Next.A.V[C] && Plane.B.V[C] == Next.B.V[C];
		}
		if (bSame)
		{
			return false;
		}
		Assign(Block, Next);
		if (Next.Error >= Plane.Error)
		{
			return false;
		}
		Plane = Next;
		return true;
	}

	static FPlane Fit(const FBlock& Block)
	{
		FPlane Plane;
		if constexpr (Channels == 1)
		{
			Plane.A.V[3] = Mode4Levels ? QuantizeReplicated<6>(Block.Min.V[3] * 256) : Block.Min.V[3];
			Plane.B.V[3] = Mode4Levels ? QuantizeReplicated<6>(Block.Max.V[3] * 256) : Block.Max.V[3];
			if (Block.Min.V[3] == Block.Max.V[3] && Plane.A.V[3] == Block.Min.V[3])
			{
				return Plane;
			}
		}
		else
		{
			int32 Widest = Begin;
			for (int32 C = Begin + 1; C < End; ++C)
			{
				if (Block.Max.V[C] - Block.Min.V[C] > Block.Max.V[Widest] - Block.Min.V[Widest])
				{
					Widest = C;
				}
			}
			if constexpr (Channels == 3)
			{
				if (Block.Max.V[Widest] == Block.Min.V[Widest])
				{
					if constexpr (Mode4Levels == 0)
					{
						return SolidRGB(Block.Min);
					}
					else
					{
						for (int32 C = 0; C < 3; ++C)
						{
							Plane.A.V[C] = Plane.B.V[C] = QuantizeReplicated<5>(Block.Min.V[C] * 256);
						}
						Assign(Block, Plane);
						return Plane;
					}
				}
			}
			// A solid RGBA block was already exact in mode 5.
			Seed(Block, Widest, Plane);
		}
		Assign(Block, Plane);
		for (int32 Pass = 0; Pass < 2 && Plane.Error; ++Pass)
		{
			if (!Refine(Block, Plane))
			{
				break;
			}
		}
		return Plane;
	}
};

// A single extra mode 5 fit gives the least accurate RGB channel
// independent weights. The remaining channels share the other plane.
int32 RotationChannel(const FBlock& Block, const FPlane& Plane, const int32* Weights)
{
	int32 Error[3] = {};
	for (int32 I = 0; I < 16; ++I)
	{
		const int32 W = Weights[Plane.Indices[I]];
		for (int32 C = 0; C < 3; ++C)
		{
			const int32 Decoded = Interpolate(Plane.A.V[C], Plane.B.V[C], W);
			Error[C] += FMath::Square(Decoded - Block.Pixels[I].V[C]);
		}
	}
	const int32 Best = Error[0] >= Error[1] ? 0 : 1;
	return Error[Best] >= Error[2] ? Best : 2;
}

/// Emit fields low bit first. Each call contributes at most eight bits.
struct FWriter
{
	uint8* Dest;
	uint32 Pending = 0;
	int32 Bits = 0;

	void Put(uint32 Value, int32 Width)
	{
		Pending |= Value << Bits;
		Bits += Width;
		if (Bits >= 8)
		{
			*Dest++ = uint8(Pending);
			Pending >>= 8;
			Bits -= 8;
		}
	}

	void Indices(const FPlane& Plane, int32 Width)
	{
		Put(Plane.Indices[0], Width - 1);
		for (int32 I = 1; I < 16; ++I)
		{
			Put(Plane.Indices[I], Width);
		}
	}
};

// Each index plane omits the high bit of texel zero. Reversing both
// endpoints and weights preserves every interpolated byte.
void Orient(FPlane& Plane, int32 Levels)
{
	if (Plane.Indices[0] >= Levels / 2)
	{
		Swap(Plane.A, Plane.B);
		for (uint8& Index : Plane.Indices)
		{
			Index = uint8(Levels - 1 - Index);
		}
	}
}

// In mode 4 the two-bit plane always precedes the three-bit
// plane. The selector bit determines which one supplies RGB.
void WriteMode4(FPlane& Color, FPlane& Alpha, bool bExtraColor, uint8* Output)
{
	FPlane& First = bExtraColor ? Alpha : Color;
	FPlane& Second = bExtraColor ? Color : Alpha;
	Orient(First, 4);
	Orient(Second, 8);
	FWriter Bits{Output};
	Bits.Put(1u << 4, 5);
	Bits.Put(0, 2);
	Bits.Put(bExtraColor ? 1 : 0, 1);
	for (int32 C = 0; C < 3; ++C)
	{
		Bits.Put(Color.A.V[C] >> 3, 5);
		Bits.Put(Color.B.V[C] >> 3, 5);
	}
	Bits.Put(Alpha.A.V[3] >> 2, 6);
	Bits.Put(Alpha.B.V[3] >> 2, 6);
	Bits.Indices(First, 2);
	Bits.Indices(Second, 3);
}

void WriteMode5(FPlane& Color, FPlane& Scalar, int32 Rotation, uint8* Output)
{
	Orient(Color, 4);
	Orient(Scalar, 4);
	FWriter Bits{Output};
	Bits.Put(1u << 5, 6);
	Bits.Put(Rotation, 2);
	for (int32 C = 0; C < 3; ++C)
	{
		Bits.Put(Color.A.V[C] >> 1, 7);
		Bits.Put(Color.B.V[C] >> 1, 7);
	}
	Bits.Put(Scalar.A.V[3], 8);
	Bits.Put(Scalar.B.V[3], 8);
	Bits.Indices(Color, 2);
	Bits.Indices(Scalar, 2);
}

void WriteMode6(FPlane& Plane, uint8* Output)
{
	Orient(Plane, 16);
	FWriter Bits{Output};
	Bits.Put(1u << 6, 7);
	for (int32 C = 0; C < 4; ++C)
	{
		Bits.Put(Plane.A.V[C] >> 1, 7);
		Bits.Put(Plane.B.V[C] >> 1, 7);
	}
	Bits.Put(Plane.A.V[3] & 1, 1);
	Bits.Put(Plane.B.V[3] & 1, 1);
	Bits.Indices(Plane, 4);
}

int32 AlphaError(const FBlock& Block, const FPlane& Plane, int32 Lane, const int32* Weights)
{
	int32 Error = 0;
	for (int32 I = 0; I < 16; ++I)
	{
		const int32 Value = Interpolate(Plane.A.V[Lane], Plane.B.V[Lane], Weights[Plane.Indices[I]]);
		Error += FMath::Square(Block.Pixels[I].V[Lane] - Value);
	}
	return Error;
}

// Return the number of alpha levels for a winning mode 4 candidate,
// or zero when mode 5 remains preferable.
int32 TryMode4(const FBlock& Block, FPlane& Color, FPlane& Scalar, int32& BestError)
{
	const int32 AlphaLimit = Scalar.Error;
	int32 AlphaLevels = 0;

	if (AlphaLimit)
	{
		FPlane Fine = TFitter<1, 8>::Fit(Block);
		if (Fine.Error < AlphaLimit)
		{
			FPlane Coarse = TFitter<3, 4>::Fit(Block);
			if (Fine.Error + Coarse.Error < BestError)
			{
				BestError = Fine.Error + Coarse.Error;
				Color = Coarse;
				Scalar = Fine;
				AlphaLevels = 8;
			}
		}
	}
	FPlane Alpha = TFitter<1, 4>::Fit(Block);
	if (Alpha.Error <= AlphaLimit && Alpha.Error < BestError)
	{
		FPlane Fine = TFitter<3, 8>::Fit(Block);
		if (Fine.Error + Alpha.Error < BestError)
		{
			BestError = Fine.Error + Alpha.Error;
			Color = Fine;
			Scalar = Alpha;
			AlphaLevels = 4;
		}
	}

	return AlphaLevels;
}
} // namespace BC7

void EncodeBC7(const FColor* Colors, bool bAlpha, uint8* Output)
{
	BC7::FBlock Block(Colors, bAlpha);
	BC7::FPlane Color = BC7::TFitter<3>::Fit(Block);
	BC7::FPlane Scalar = BC7::TFitter<1>::Fit(Block);
	int32 BestError = Color.Error + Scalar.Error;
	if (!BestError)
	{
		BC7::WriteMode5(Color, Scalar, 0, Output);
		return;
	}

	// A color fit must not consume the error budget of an independent
	// mask. Compare the reconstructed alpha plane before accepting a
	// shared index or a rotation that moves alpha into an RGB lane.
	const bool bConstantAlpha = Block.Min.V[3] == Block.Max.V[3];
	const int32 AlphaLimit = Scalar.Error;
	const int32 AlphaLevels = bConstantAlpha ? 0 : BC7::TryMode4(Block, Color, Scalar, BestError);

	if (BestError && (bConstantAlpha || !Block.bBinaryAlpha))
	{
		BC7::FPlane Joint = BC7::TFitter<4>::Fit(Block);
		const bool bJoint = Joint.Error < BestError &&
		                    (bConstantAlpha || BC7::AlphaError(Block, Joint, 3, BC7::Weights6) <= AlphaLimit);
		if (bJoint)
		{
			BestError = Joint.Error;
		}
		if (BestError && (!bConstantAlpha || Block.bBinaryAlpha))
		{
			const int32* Weights = bJoint ? BC7::Weights6 : AlphaLevels == 4 ? BC7::EightWeights : BC7::Weights5;
			const int32 Channel = BC7::RotationChannel(Block, bJoint ? Joint : Color, Weights);
			Block.Rotate(Channel);
			BC7::FPlane Rotated = BC7::TFitter<3>::Fit(Block);
			if (Rotated.Error < BestError &&
			    (bConstantAlpha || BC7::AlphaError(Block, Rotated, Channel, BC7::Weights5) <= AlphaLimit))
			{
				BC7::FPlane Independent = BC7::TFitter<1>::Fit(Block);
				if (Rotated.Error + Independent.Error < BestError)
				{
					BC7::WriteMode5(Rotated, Independent, Channel + 1, Output);
					return;
				}
			}
		}
		if (bJoint)
		{
			BC7::WriteMode6(Joint, Output);
			return;
		}
	}
	if (AlphaLevels)
	{
		BC7::WriteMode4(Color, Scalar, AlphaLevels == 4, Output);
	}
	else
	{
		BC7::WriteMode5(Color, Scalar, 0, Output);
	}
}
} // namespace ModContent::Texture::Blocks
