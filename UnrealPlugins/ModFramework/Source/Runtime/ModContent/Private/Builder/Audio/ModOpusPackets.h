// Copyright (c) 2026 Nelaric Contributors
/** @file ModOpusPackets.h
 * @brief Produces the packet sequence consumed by UE's Opus decoder.
 */
#pragma once

#include <cstdint>
#include <cstring>
#include <opus_multistream.h>

/// Channel and timing rules for UE 5.6 Opus payloads.
namespace ModContent::Sound
{
/// A single encoder state per wave, backed by caller-owned storage.
class FOpusPackets
{
public:
	/// Five streams at most, including self-delimiting frame lengths.
	static constexpr std::int32_t MaxPacketBytes = 5 * 1280;
	/// Maximum interleaved input count in a 20 ms packet.
	static constexpr std::int32_t MaxSamples = 960 * 8;

	/// Playback rate stored in the UE header.
	std::uint32_t SampleRate = 0;
	/// Rate selected from the five supported libopus clocks.
	std::uint32_t CodecRate = 0;
	/// Number of samples per channel in one packet.
	std::int32_t PacketFrames = 0;
	/// Number of complete packets including preroll and final padding.
	std::int32_t Count = 0;
	/// Initial silent frames consumed on playback and after seeking.
	std::int32_t Preroll = 0;
	/// Additional frames skipped for libopus lookahead.
	std::int32_t Delay = 0;
	/// Unused samples per channel after the end of the signal.
	std::int32_t Padding = 0;

	/** @brief Finds the end of a sequence of complete streamed packets.
	 * @param Offsets Monotone packet starts followed by the payload size.
	 * @param First First packet of this chunk.
	 * @param End Exclusive packet bound including any preload limit.
	 * @param Available Byte budget after the fixed seek table header.
	 * @return Exclusive end, or First if no packet fits.
	 * @details The constant-rate seek table has one uint16 per entry.
	 */
	static std::int32_t ChunkEnd(const std::int32_t* Offsets, std::int32_t First, std::int32_t End,
	                             std::int32_t Available)
	{
		auto NextPacket = First;
		while (NextPacket < End)
		{
			const auto Bytes = Offsets[NextPacket + 1] - Offsets[NextPacket];
			if (Bytes <= 0 || Bytes > Available - 2)
			{
				break;
			}
			Available -= Bytes + 2;
			++NextPacket;
		}
		return NextPacket;
	}

	/** @brief Gets storage for the selected UE speaker layout.
	 * @param Channels Interleaved source channel count.
	 * @return Bytes required by libopus or zero for an invalid layout.
	 */
	static std::int32_t StorageSize(std::int32_t Channels)
	{
		if (Channels < 1 || Channels > 8)
		{
			return 0;
		}
		const auto Pairs = Coupled(Channels);
		return opus_multistream_encoder_get_size(Channels - Pairs, Pairs);
	}

	/** @brief Initializes a bounded stream from interleaved PCM16.
	 * @param Storage Aligned memory of at least StorageSize bytes.
	 * @param Channels UE speaker count from one through eight.
	 * @param Rate Playback rate after device resampling.
	 * @param Frames Valid frames per channel.
	 * @param Quality Effective quality from one through one hundred.
	 * @return True when encoder timing and bitrate are available.
	 */
	bool Initialize(void* Storage, std::int32_t Channels, std::uint32_t Rate, std::int32_t Frames, std::int32_t Quality)
	{
		if (!Storage || Channels < 1 || Channels > 8 || Frames < 1 || Frames > (64 * 1024 * 1024) / Channels ||
		    Rate < 1000 || Rate > 384000 || Quality < 1 || Quality > 100)
		{
			return false;
		}
		SampleRate = Rate;
		CodecRate = Rate <= 8000 ? 8000 : Rate <= 12000 ? 12000 : Rate <= 16000 ? 16000 : Rate <= 24000 ? 24000 : 48000;
		PacketFrames = static_cast<std::int32_t>(CodecRate / 50);
		Preroll = 4 * PacketFrames;
		// UE's decoder expects speaker channels in engine order. Supply
		// the same mapping to libopus so no intermediate reordering is
		// needed. Coupled streams precede the independent channels.
		static constexpr unsigned char Surround[][8] = {
		    {0, 1, 4, 2, 3}, {0, 1, 4, 5, 2, 3}, {0, 1, 4, 6, 2, 3, 5}, {0, 1, 6, 7, 2, 3, 4, 5}};
		static constexpr unsigned char Direct[] = {0, 1, 2, 3};
		const auto* Mapping = Channels <= 4 ? Direct : Surround[Channels - 5];
		const auto Pairs = Coupled(Channels);
		State = static_cast<OpusMSEncoder*>(Storage);
		const std::int32_t Bitrate = Channels * (16000 + (Quality - 1) * 80000 / 99);
		if (opus_multistream_encoder_init(State, CodecRate, Channels, Channels - Pairs, Pairs, Mapping,
		                                  OPUS_APPLICATION_AUDIO) != OPUS_OK ||
		    opus_multistream_encoder_ctl(State, OPUS_SET_BITRATE(Bitrate)) != OPUS_OK ||
		    opus_multistream_encoder_ctl(State, OPUS_GET_LOOKAHEAD(&Delay)) != OPUS_OK || Delay < 0 ||
		    Delay > PacketFrames)
		{
			return false;
		}
		Index = 0;
		ChannelCount = Channels;
		ActiveFrames = Frames;
		const auto Total = Frames + Preroll + Delay;
		Count = (Total + PacketFrames - 1) / PacketFrames;
		Padding = Count * PacketFrames - Total;
		return true;
	}

	/** @brief Encodes the next complete packet without duplicating the wave.
	 * @param Source Complete post-resample interleaved signal.
	 * @param Scratch Writable space for MaxSamples samples.
	 * @param Output Writable space for MaxPacketBytes bytes.
	 * @param Capacity Maximum encoded size to fit a streamed chunk.
	 * @return Byte count on success or zero on error or exhaustion.
	 * @pre Initialize succeeded and its storage is still live.
	 */
	std::int32_t Next(const std::int16_t* Source, std::int16_t* Scratch, std::uint8_t* Output, std::int32_t Capacity)
	{
		if (Index >= Count || Capacity <= 0 || Capacity > MaxPacketBytes)
		{
			return 0;
		}
		const auto Start = Index * PacketFrames - Preroll;
		const std::int16_t* Input = Scratch;
		if (Start >= 0 && Start + PacketFrames <= ActiveFrames)
		{
			Input = Source + Start * ChannelCount;
		}
		else
		{
			std::memset(Scratch, 0, PacketFrames * ChannelCount * sizeof(*Scratch));
			if (Start >= 0 && Start < ActiveFrames)
			{
				std::memcpy(Scratch, Source + Start * ChannelCount,
				            (ActiveFrames - Start) * ChannelCount * sizeof(*Scratch));
			}
		}
		const int Size = opus_multistream_encode(State, Input, PacketFrames, Output, Capacity);
		if (Size <= 0 || Size > Capacity)
		{
			return 0;
		}
		++Index;
		return Size;
	}

private:
	static constexpr std::int32_t Coupled(std::int32_t Channels)
	{
		return Channels <= 4 ? Channels / 2 : Channels <= 6 ? 2 : 3;
	}

	OpusMSEncoder* State = nullptr;
	std::int32_t ChannelCount = 0;
	std::int32_t ActiveFrames = 0;
	std::int32_t Index = 0;
};
} // namespace ModContent::Sound
