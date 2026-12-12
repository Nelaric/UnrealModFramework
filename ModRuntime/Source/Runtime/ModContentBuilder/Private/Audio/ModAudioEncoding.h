// Copyright (c) 2026 Nelaric Contributors
/** @file ModAudioEncoding.h
 * @brief Produces RIFF data for the engine's runtime PCM and ADPCM decoders.
 */
#pragma once

#include "Audio/ModAudioFormat.h"

/// Helpers for the native SoundWave resource builder.
namespace ModContent::Sound
{
/// RIFF components ready for memory playback or streaming.
struct FEncodedWave
{
	/// RIFF metadata and length of the complete encoded payload.
	TArray<uint8> Header;
	/// Frame-interleaved PCM or blocks in the selected decoder's channel order.
	TArray<uint8> Samples;
	/// Smallest independent unit that must not cross a chunk boundary, in bytes.
	int32 Alignment = 0;
};

/** @brief Encodes the post-resample samples using the selected native
 * decoder's layout.
 * @param Wave Validated channel, frame and rate values after resampling.
 * @param Samples Interleaved PCM16, with exactly Wave.Frames * Wave.Channels
 * elements.
 * @param Out Empty destination for the encoded header and sample payload.
 * @pre Wave passed FWaveHeader::IsValid and Samples match the header.
 */
void EncodeWave(const FWaveHeader& Wave, TConstArrayView<int16> Samples, FEncodedWave& Out);
} // namespace ModContent::Sound
