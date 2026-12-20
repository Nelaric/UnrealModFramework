// Copyright (c) 2026 Nelaric Contributors
/** @file ModOpusStream.cpp
 * @brief Builds packet-aligned UE Opus chunks and native seek tables.
 */
#include "ModOpusStream.h"

#include "AudioDecompress.h"
#include "Serialization/MemoryWriter.h"
#include "Sound/StreamedAudioChunkSeekTable.h"

THIRD_PARTY_INCLUDES_START
#include "ModOpusPackets.h"
THIRD_PARTY_INCLUDES_END

namespace ModContent::Sound
{
void ResolveCoding(FWaveHeader& Wave, const FModPlatformProfile& Profile)
{
	if (Wave.Coding != ECoding::Opus && Wave.Coding != ECoding::Project)
	{
		return;
	}

	const float Scaled = FMath::Clamp(Wave.Quality * Profile.AudioQualityModifier, 1.f, 100.f);
	Wave.Quality = static_cast<uint8>(FMath::FloorToInt(Scaled));
	const bool bProject = Wave.Coding == ECoding::Project;
	if (Profile.bOpusAudio && (!bProject || Profile.ProjectAudioFormat == TEXT("OPUS")))
	{
		Wave.Coding = ECoding::Opus;
	}
	else if (bProject && Profile.ProjectAudioFormat == TEXT("ADPCM") && Wave.Quality < 100)
	{
		Wave.Coding = ECoding::Adpcm;
	}
	else
	{
		// The archive still contains samples. Missing optional decoders
		// therefore do not prevent this Mod from playing on another host.
		Wave.Coding = ECoding::Pcm;
	}
}

namespace
{
float PreloadSeconds(const FWaveHeader& Wave, const FModPlatformProfile& Profile)
{
	if (!Profile.bInlineFirstAudioChunk || Wave.FirstChunk == EFirstChunk::Demand ||
	    (Wave.FirstChunk == EFirstChunk::Host && !Profile.bPreloadAudioByDefault))
	{
		return 0.f;
	}
	const FString Platform = Profile.Platform == TEXT("Win64") ? TEXT("Windows") : Profile.Platform;
	for (int32 I = 0; I < UE_ARRAY_COUNT(AudioPlatforms); ++I)
	{
		if (Platform == AudioPlatforms[I] && Wave.FirstSeconds[I] > 0.f)
		{
			return Wave.FirstSeconds[I];
		}
	}
	return Profile.FirstAudioChunkSeconds;
}

bool PlanChunks(const FWaveHeader& Wave, const FModPlatformProfile& Profile, const FOpusPackets& Packets,
                const FEncodedWave& Encoded, TArray<FOpusChunk>& Chunks)
{
	const float Seconds = PreloadSeconds(Wave, Profile);
	int32 FirstEnd = Packets.Count;
	if (Seconds > 0.f)
	{
		// Bound the duration before converting to a frame count. Preroll
		// and encoder delay precede the first audible sample.
		const int32 Wanted = static_cast<int32>(FMath::Min(double(Wave.Frames), double(Seconds) * Wave.SampleRate));
		const int32 Frames = FMath::Max(MONO_PCM_BUFFER_SAMPLES, Wanted) + Packets.Preroll + Packets.Delay;
		FirstEnd = FMath::Min(FirstEnd, FMath::DivideAndRoundUp(Frames, Packets.PacketFrames));
	}
	const int32 FixedBytes = FStreamedAudioChunkSeekTable::CalcSize(1) - int32(sizeof(uint16));
	const int32 Available = Profile.AudioChunkSize - FixedBytes;
	int64 Total = Encoded.Header.Num() + int64(Encoded.Blocks.Num());
	for (int32 First = 0; First < Packets.Count;)
	{
		const int32 End =
		    FOpusPackets::ChunkEnd(Encoded.PacketOffsets.GetData(), First, First ? Packets.Count : FirstEnd, Available);
		if (End <= First)
		{
			return false;
		}
		const int32 TableSize = FStreamedAudioChunkSeekTable::CalcSize(End - First);
		const int32 Bytes = Encoded.PacketOffsets[End] - Encoded.PacketOffsets[First];
		// Native metadata includes the optional four-byte seek position.
		Total += TableSize + 36;
		if (Total > MaxSectionSize || TableSize > Profile.AudioChunkSize - Bytes)
		{
			return false;
		}
		Chunks.Add({First, End - First, uint32(First * Packets.PacketFrames), First == 0 && Seconds > 0.f});
		First = End;
	}
	return !Chunks.IsEmpty();
}
} // namespace

bool AppendCodecKey(const FResourceSlot& Slot, const FModPlatformProfile& Profile, TArray<FString>& Fields,
                    FString& Error)
{
	if (Slot.Version == Version || Slot.Version == EditedVersion)
	{
		return true;
	}
	FWaveHeader Wave;
	FMemoryReader Reader(Slot.Input, true);
	Wave.Serialize(Reader, Slot.Version);
	if (Reader.IsError() || !Wave.SampleBytes(Slot.Version))
	{
		Error = TEXT("Invalid portable audio codec settings.");
		return false;
	}
	ResolveCoding(Wave, Profile);
	Fields.Add(LexToString(static_cast<uint8>(Wave.Coding)));
	if (Wave.Coding == ECoding::Opus)
	{
		Fields.Add(LexToString(Wave.Quality));
		if (Profile.bAudioStreaming && !Wave.ForceInline)
		{
			const float Seconds = PreloadSeconds(Wave, Profile);
			Fields.Add(LexToString(FPlatformMemory::ReadUnaligned<uint32>(&Seconds)));
		}
	}
	return true;
}

bool EncodeOpus(const FWaveHeader& Wave, TConstArrayView<int16> Samples, const FModPlatformProfile& Profile,
                FEncodedWave& Out, TArray<FOpusChunk>& Chunks)
{
	const int32 StorageSize = FOpusPackets::StorageSize(Wave.Channels);
	if (StorageSize <= 0 || Wave.Coding != ECoding::Opus || Samples.Num() != int64(Wave.Frames) * Wave.Channels)
	{
		return false;
	}
	TArray<uint8> Storage;
	Storage.SetNumUninitialized(StorageSize);
	FOpusPackets Packets;
	if (!Packets.Initialize(Storage.GetData(), Wave.Channels, Wave.SampleRate, Wave.Frames, Wave.Quality))
	{
		return false;
	}

	// UE 5.6 reads a packed header followed by length-prefixed packets.
	// SampleRate controls playback, while CodecRate controls libopus.
	uint8 Signature[8] = {'U', 'E', 'O', 'P', 'U', 'S', 0, 0};
	uint8 VersionByte = 0;
	uint8 Channels = static_cast<uint8>(Wave.Channels);
	uint64 Active = Wave.Frames;
	uint32 Count = Packets.Count;
	FMemoryWriter Header(Out.Header, true);
	Header.Serialize(Signature, sizeof(Signature));
	Header << VersionByte << Channels << Packets.SampleRate << Packets.CodecRate << Active << Count << Packets.Delay
	       << Packets.Preroll << Packets.Padding;
	if (Header.IsError())
	{
		return false;
	}

	int32 Capacity = FOpusPackets::MaxPacketBytes;
	if (!Wave.ForceInline)
	{
		Capacity = FMath::Min(Capacity, Profile.AudioChunkSize - FStreamedAudioChunkSeekTable::CalcSize(1) - 2);
	}
	TArray<int16> Scratch;
	Scratch.SetNumUninitialized(Packets.PacketFrames * Channels);
	TArray<uint8> Payload;
	Payload.SetNumUninitialized(FOpusPackets::MaxPacketBytes);
	Out.Alignment = 1;
	Out.PacketFrames = Packets.PacketFrames;
	Out.PacketOffsets.Reserve(Packets.Count + 1);
	Out.PacketOffsets.Add(0);
	for (int32 Index = 0; Index < Packets.Count; ++Index)
	{
		const int32 Size = Packets.Next(Samples.GetData(), Scratch.GetData(), Payload.GetData(), Capacity);
		if (Size <= 0 || Size > MAX_uint16 - 2 || Size + 2 > MaxSampleBytes - Out.Blocks.Num())
		{
			return false;
		}
		Out.Blocks.Add(static_cast<uint8>(Size));
		Out.Blocks.Add(static_cast<uint8>(Size >> 8));
		Out.Blocks.Append(Payload.GetData(), Size);
		Out.PacketOffsets.Add(Out.Blocks.Num());
	}
	return Wave.ForceInline || PlanChunks(Wave, Profile, Packets, Out, Chunks);
}

bool AssembleOpusChunk(const FEncodedWave& Encoded, const FOpusChunk& Chunk, TArray<uint8>& Bytes)
{
	const int32 Start = Encoded.PacketOffsets[Chunk.First];
	const int32 Size = Encoded.PacketOffsets[Chunk.First + Chunk.Count] - Start;
	FStreamedAudioChunkSeekTable Table;
	for (int32 Index = 0; Index < Chunk.Count; ++Index)
	{
		Table.Add(Chunk.StartFrame + Index * Encoded.PacketFrames, Encoded.PacketOffsets[Chunk.First + Index] - Start);
	}
	Bytes.Reset(Table.CalcSize() + Size);
	FMemoryWriter Writer(Bytes, true);
	if (!Table.Serialize(Writer) || Writer.IsError() || Writer.Tell() != Table.CalcSize())
	{
		return false;
	}
	Bytes.Append(Encoded.Blocks.GetData() + Start, Size);
	return true;
}
} // namespace ModContent::Sound
