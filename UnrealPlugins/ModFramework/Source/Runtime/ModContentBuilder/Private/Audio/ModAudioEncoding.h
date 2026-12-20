// Copyright (c) 2026 Nelaric Contributors
/** @file ModAudioEncoding.h
 * @brief Produces RIFF data for the engine's runtime PCM and ADPCM decoders.
 */
#pragma once

#include "Audio/ModAudioFormat.h"

/// Helpers for the native SoundWave resource builder.
namespace ModContent::Sound
{
/// Codec header and encoded samples ready for the native reader.
struct FEncodedWave
{
	/// Native RIFF or UE Opus metadata.
	TArray<uint8> Header;
	/// ADPCM blocks or framed Opus packets. PCM uses the original input.
	TArray<uint8> Blocks;
	/// Smallest independent unit that must not cross a chunk boundary, in bytes.
	int32 Alignment = 0;
	/// Opus packet starts plus one final end offset.
	TArray<int32> PacketOffsets;
	/// Decoded frames per channel in one Opus packet.
	int32 PacketFrames = 0;
};

/** @brief Encodes the post-resample samples using the selected native
 * decoder's layout.
 * @param Wave Validated channel, frame and rate values after resampling.
 * @param Samples Interleaved PCM16, with exactly Wave.Frames * Wave.Channels
 * elements.
 * @param Out Empty destination for the header and any ADPCM blocks.
 * @return Byte view backed by Samples for PCM or Out.Blocks for ADPCM.
 * The backing array must remain valid until serialization ends.
 * @pre Wave passed FWaveHeader::IsValid and Samples match the header.
 */
TArrayView<uint8> EncodeWave(const FWaveHeader& Wave, TArrayView<int16> Samples, FEncodedWave& Out);
} // namespace ModContent::Sound
