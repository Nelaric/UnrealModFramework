// Copyright (c) 2026 Nelaric Contributors
/** @file ModOpusStream.h
 * @brief Encodes SoundWave data for the native UE Opus reader.
 */
#pragma once

#include "ModAudioEncoding.h"
#include "ModContentBuilder.h"

/// Target codec and seek metadata for portable SoundWave sources.
namespace ModContent::Sound
{
/// Complete packets in a single audio chunk, excluding the codec header.
struct FOpusChunk
{
	/// Index of the first packet in the encoded wave.
	int32 First = 0;
	/// Number of contiguous packets.
	int32 Count = 0;
	/// Frame number used by the native chunk selection code.
	uint32 StartFrame = 0;
	/// First audio chunk may reside beside the codec header.
	bool bInline = false;
};

/** @brief Selects an available decoder and applies target quality.
 * @param Wave Validated input updated to a concrete encoding.
 * @param Profile Device capabilities captured on the game thread.
 */
void ResolveCoding(FWaveHeader& Wave, const FModPlatformProfile& Profile);

/** @brief Hashes only the codec decisions relevant to one wave.
 * @param Slot Audio resource with validated playback properties.
 * @param Profile Device capabilities captured on the game thread.
 * @param Fields Receives codec, quality and applicable preload duration.
 * @param Error Diagnostic for malformed wave settings.
 * @return True if the codec settings could be resolved.
 */
bool AppendCodecKey(const FResourceSlot& Slot, const FModPlatformProfile& Profile, TArray<FString>& Fields,
                    FString& Error);

/** @brief Encodes UE Opus frames and plans packet-aligned chunks.
 * @param Wave Validated effective codec settings and frame count.
 * @param Samples Interleaved PCM16 in UE speaker order.
 * @param Profile Host chunk and preload settings.
 * @param Out Empty destination for the native header and packets.
 * @param Chunks Receives the audio ranges for streaming waves only.
 * @return False for invalid timing, unavailable codec or budget overflow.
 */
bool EncodeOpus(const FWaveHeader& Wave, TConstArrayView<int16> Samples, const FModPlatformProfile& Profile,
                FEncodedWave& Out, TArray<FOpusChunk>& Chunks);

/** @brief Constructs one seek table and its packet payload.
 * @param Encoded Validated packet offsets and bytes.
 * @param Chunk Range produced by EncodeOpus.
 * @param Bytes Receives the complete native audio chunk.
 * @return True if the table and encoded packet boundaries agree.
 */
bool AssembleOpusChunk(const FEncodedWave& Encoded, const FOpusChunk& Chunk, TArray<uint8>& Bytes);
} // namespace ModContent::Sound
