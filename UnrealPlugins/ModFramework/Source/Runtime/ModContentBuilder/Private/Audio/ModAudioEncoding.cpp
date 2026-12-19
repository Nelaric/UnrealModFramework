// Copyright (c) 2026 Nelaric Contributors
/** @file ModAudioEncoding.cpp
 * @brief Encodes per-channel Microsoft ADPCM blocks and native uncompressed
 * waveform frames.
 */
#include "ModAudioEncoding.h"

#include "Serialization/MemoryWriter.h"

namespace ModContent::Sound
{
namespace
{
// A Microsoft ADPCM block has seven bytes of state, including the first two samples.
// UE stores a complete mono block for each channel even in a multichannel file.
constexpr int32 BlockBytes = 512;
constexpr int32 BlockFrames = 2 + 2 * (BlockBytes - 7);
constexpr int16 Coefficients[][2] = {{256, 0}, {512, -256}, {0, 0}, {192, 64}, {240, 0}, {460, -208}, {392, -232}};
constexpr int32 StepScale[] = {230, 230, 230, 230, 307, 409, 512, 614, 768, 614, 512, 409, 307, 230, 230, 230};

int32 Predict(int32 Predictor, int32 Recent, int32 Prior)
{
	return (Coefficients[Predictor][0] * Recent + Coefficients[Predictor][1] * Prior) / 256;
}

// Estimate the initial scale and predictor from the first few frames. Starting with a
// fixed delta makes quiet introductions followed by sharp attacks unnecessarily noisy.
uint8 ChoosePredictor(const int16* Channel, int32 Stride, int32 Frames, int32& Step)
{
	const int32 Count = FMath::Min(Frames, 32);
	int32 BestResidual = MAX_int32;
	uint8 Best = 0;
	for (uint8 Index = 0; Index < UE_ARRAY_COUNT(Coefficients); ++Index)
	{
		int32 Residual = 0;
		for (int32 Frame = 2; Frame < Count; ++Frame)
		{
			const int32 Guess = Predict(Index, Channel[(Frame - 1) * Stride], Channel[(Frame - 2) * Stride]);
			Residual += FMath::Abs(Channel[Frame * Stride] - Guess);
		}
		if (Residual < BestResidual)
		{
			BestResidual = Residual;
			Best = Index;
		}
	}
	Step = FMath::Clamp(BestResidual / FMath::Max(1, Count - 2), 16, 32767);
	return Best;
}

void EncodeBlock(const int16* Channel, int32 Stride, int32 Frames, uint8* Dest)
{
	int32 Step;
	const uint8 Predictor = ChoosePredictor(Channel, Stride, Frames, Step);
	int32 Prior = Channel[0];
	int32 Recent = Frames > 1 ? Channel[Stride] : Prior;
	Dest[0] = Predictor;
	auto StoreWord = [](uint8* Bytes, uint16 Value)
	{
		Bytes[0] = static_cast<uint8>(Value);
		Bytes[1] = static_cast<uint8>(Value >> 8);
	};
	StoreWord(Dest + 1, static_cast<uint16>(Step));
	StoreWord(Dest + 3, static_cast<uint16>(Recent));
	StoreWord(Dest + 5, static_cast<uint16>(Prior));
	for (int32 Frame = 2; Frame < Frames; ++Frame)
	{
		const int32 Guess = Predict(Predictor, Recent, Prior);
		const int32 Difference = Channel[Frame * Stride] - Guess;
		const int32 Quantized = FMath::Clamp((Difference + FMath::Sign(Difference) * (Step / 2)) / Step, -8, 7);
		const int32 Code = Quantized & 15;
		Dest[7 + (Frame - 2) / 2] |= static_cast<uint8>(Code << ((Frame & 1) ? 0 : 4));
		// Predict from what the decoder can reconstruct, never from the original sample.
		Prior = Recent;
		Recent = FMath::Clamp(Guess + Quantized * Step, -32768, 32767);
		Step = FMath::Max(16, Step * StepScale[Code] / 256);
	}
}

void EncodeAdpcm(const FWaveHeader& Wave, TConstArrayView<int16> Samples, FEncodedWave& Out)
{
	const int32 Blocks = FMath::DivideAndRoundUp(Wave.Frames, BlockFrames);
	Out.Alignment = BlockBytes * Wave.Channels;
	Out.Blocks.SetNumZeroed(Blocks * Out.Alignment);
	for (int32 Block = 0; Block < Blocks; ++Block)
	{
		const int32 Base = Block * BlockFrames;
		const int32 Count = FMath::Min(BlockFrames, Wave.Frames - Base);
		for (int32 Channel = 0; Channel < Wave.Channels; ++Channel)
		{
			// The stream decoder advances all channels together. The non-streaming
			// decoder walks a complete mono channel before advancing to the next.
			const int32 Position = Wave.ForceInline ? Channel * Blocks + Block : Block * Wave.Channels + Channel;
			EncodeBlock(Samples.GetData() + Base * Wave.Channels + Channel, Wave.Channels, Count,
			            Out.Blocks.GetData() + Position * BlockBytes);
		}
	}
}

void WriteRiffHeader(const FWaveHeader& Wave, FEncodedWave& Out, int32 DataSize)
{
	const bool bAdpcm = Wave.Coding == ECoding::Adpcm;
	constexpr int32 ExtraBytes = 4 + 4 * UE_ARRAY_COUNT(Coefficients) + 4;
	int32 FormatSize = 18 + (bAdpcm ? ExtraBytes : 0);
	int32 RiffSize = 20 + FormatSize + DataSize;
	uint16 Codec = bAdpcm ? 2 : 1;
	uint16 Channels = Wave.Channels;
	uint32 Rate = Wave.SampleRate;
	uint16 Alignment = bAdpcm ? BlockBytes : Out.Alignment;
	uint32 BytesPerSecond = bAdpcm ? Rate / BlockFrames * BlockBytes : Rate * Alignment;
	uint16 Bits = bAdpcm ? 4 : 16;
	uint16 Extra = bAdpcm ? ExtraBytes : 0;

	FMemoryWriter Writer(Out.Header, true);
	uint32 Riff = 0x46464952;
	uint32 WaveTag = 0x45564157;
	uint32 Format = 0x20746d66;
	uint32 Data = 0x61746164;
	Writer << Riff << RiffSize << WaveTag << Format << FormatSize;
	Writer << Codec << Channels << Rate << BytesPerSecond << Alignment << Bits << Extra;
	if (bAdpcm)
	{
		uint16 SamplesPerBlock = BlockFrames;
		uint16 CoefficientCount = UE_ARRAY_COUNT(Coefficients);
		Writer << SamplesPerBlock << CoefficientCount;
		for (const auto& Pair : Coefficients)
		{
			int16 First = Pair[0];
			int16 Second = Pair[1];
			Writer << First << Second;
		}
		// UE appends the precise frame count to the MS ADPCM format extension.
		// This prevents the final block's zero padding from altering loop duration.
		int32 ExactFrames = Wave.Frames;
		Writer << ExactFrames;
	}
	Writer << Data << DataSize;
}
} // namespace

TArrayView<uint8> EncodeWave(const FWaveHeader& Wave, TArrayView<int16> Samples, FEncodedWave& Out)
{
	if (Wave.Coding == ECoding::Adpcm)
	{
		EncodeAdpcm(Wave, Samples, Out);
		WriteRiffHeader(Wave, Out, Out.Blocks.Num());
		return MakeArrayView(Out.Blocks);
	}

	// PCM16 is already interleaved in the native decoder's byte order.
	// Keep one source buffer even when a wave spans many stream chunks.
	Out.Alignment = sizeof(int16) * Wave.Channels;
	const int32 Bytes = Samples.Num() * sizeof(int16);
	WriteRiffHeader(Wave, Out, Bytes);
	return MakeArrayView(reinterpret_cast<uint8*>(Samples.GetData()), Bytes);
}
} // namespace ModContent::Sound
