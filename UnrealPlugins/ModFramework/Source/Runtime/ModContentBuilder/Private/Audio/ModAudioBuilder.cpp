// Copyright (c) 2026 Nelaric Contributors
/** @file ModAudioBuilder.cpp
 * @brief Materializes SoundWave stream chunks and inline formats for a cooked
 * UE game.
 */
#include "ModAudioBuilder.h"

#include "ModAudioEncoding.h"
#include "ModExternalBulk.h"

#include "AudioCompressionSettingsUtils.h"
#include "AudioDecompress.h"
#include "AudioResampler.h"
#include "Containers/StringConv.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProperties.h"
#include "IWaveformTransformation.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Serialization/BulkData.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "UObject/Class.h"

namespace ModContent
{
namespace
{
using namespace Sound;

/// Playback metadata and interleaved PCM16 or floating-point samples.
struct FAudioSource
{
	FWaveHeader Wave;
	TArray<FSoundWaveCuePoint> Markers;
	TArray<int16> Samples;
	Audio::VectorOps::FAlignedFloatBuffer Signal;
};

bool ReadMarker(FArchive& Reader, int32 Frames, FSoundWaveCuePoint& Marker)
{
	FCueHeader Cue;
	Cue.Serialize(Reader);
	if (Reader.IsError() || !Cue.IsValid(Frames) || Cue.LabelBytes > Reader.TotalSize() - Reader.Tell())
	{
		return false;
	}
	Marker.CuePointID = Cue.Id;
	Marker.FramePosition = Cue.Position;
	Marker.FrameLength = Cue.Length;
	Marker.SetLoopRegion(Cue.IsLoop != 0);
	if (Cue.LabelBytes > 0)
	{
		TArray<ANSICHAR> Bytes;
		Bytes.SetNumUninitialized(Cue.LabelBytes);
		Reader.Serialize(Bytes.GetData(), Bytes.Num());
		if (Reader.IsError() || Bytes.Contains(0))
		{
			return false;
		}
		const FUTF8ToTCHAR Label(Bytes.GetData(), Bytes.Num());
		Marker.Label = FString(Label.Length(), Label.Get());
		const FTCHARToUTF8 Encoded(*Marker.Label);
		if (Encoded.Length() != Bytes.Num() || FMemory::Memcmp(Encoded.Get(), Bytes.GetData(), Bytes.Num()) != 0)
		{
			return false;
		}
	}
	return true;
}

bool ReadAudioSource(const FResourceSlot& Slot, FAudioSource& Source)
{
	FMemoryReader Reader(Slot.Input, true);
	Source.Wave.Serialize(Reader);
	const int32 SampleBytes = Source.Wave.SampleBytes(Slot.Version);
	if (Reader.IsError() || !SampleBytes)
	{
		return false;
	}
	const int32 Samples = Source.Wave.Frames * Source.Wave.Channels;
	// Keep the marker reader out of the sample span even if its last label is malformed.
	const int64 MarkerEnd = Reader.TotalSize() - SampleBytes;
	if (MarkerEnd < Reader.Tell())
	{
		return false;
	}
	Reader.SetLimitSize(MarkerEnd);
	for (int32 Index = 0; Index < Source.Wave.CueCount; ++Index)
	{
		if (!ReadMarker(Reader, Source.Wave.Frames, Source.Markers.AddDefaulted_GetRef()))
		{
			return false;
		}
	}
	if (Reader.Tell() != MarkerEnd)
	{
		return false;
	}
	Reader.SetLimitSize(Slot.Input.Num());
	if (Slot.Version == Sound::EditedVersion)
	{
		Source.Signal.SetNumUninitialized(Samples);
		Reader.Serialize(Source.Signal.GetData(), SampleBytes);
		if (Reader.IsError())
		{
			return false;
		}
		for (float Value : Source.Signal)
		{
			if (!FMath::IsFinite(Value))
			{
				return false;
			}
		}
		return true;
	}
	Source.Samples.SetNumUninitialized(Samples);
	Reader.Serialize(Source.Samples.GetData(), SampleBytes);
	return !Reader.IsError();
}

bool ResampleAudio(FAudioSource& Source, int32 Rate)
{
	FWaveHeader& Wave = Source.Wave;
	if (Rate < 1000 || Wave.SampleRate > static_cast<uint32>(Rate) * 256)
	{
		return false;
	}
	auto& Input = Source.Signal;
	if (Input.IsEmpty())
	{
		Input.SetNumUninitialized(Source.Samples.Num());
		for (int32 Index = 0; Index < Input.Num(); ++Index)
		{
			Input[Index] = static_cast<float>(Source.Samples[Index]) / PcmScale;
		}
		Source.Samples.Empty();
	}
	Audio::FResamplingParameters Params{Audio::EResamplingMethod::BestSinc, Wave.Channels,
	                                    static_cast<float>(Wave.SampleRate), static_cast<float>(Rate), Input};
	const int32 Capacity = Audio::GetOutputBufferSize(Params);
	if (Capacity <= 0 || Capacity > MaxSampleBytes / 2)
	{
		return false;
	}
	Audio::VectorOps::FAlignedFloatBuffer Buffer;
	Buffer.SetNumUninitialized(Capacity);
	Audio::FResamplerResults Result;
	Result.OutBuffer = &Buffer;
	if (!Audio::Resample(Params, Result) || Result.InputFramesUsed != Wave.Frames ||
	    Result.OutputFramesGenerated <= 0 || Result.OutputFramesGenerated > Capacity / Wave.Channels)
	{
		return false;
	}
	Buffer.SetNum(Result.OutputFramesGenerated * Wave.Channels, EAllowShrinking::No);
	Input = MoveTemp(Buffer);

	// UE scales cue position and duration independently, using a float
	// ratio. Computing the difference of two scaled endpoints can add a frame.
	const float Ratio = static_cast<float>(Rate) / Wave.SampleRate;
	for (FSoundWaveCuePoint& Marker : Source.Markers)
	{
		Marker.FramePosition = FMath::Min<int64>(FMath::FloorToInt64(static_cast<float>(Marker.FramePosition) * Ratio),
		                                         Result.OutputFramesGenerated);
		Marker.FrameLength = FMath::Min<int64>(FMath::FloorToInt64(static_cast<float>(Marker.FrameLength) * Ratio),
		                                       Result.OutputFramesGenerated - Marker.FramePosition);
	}
	Wave.Frames = Result.OutputFramesGenerated;
	Wave.SampleRate = Rate;
	return true;
}

bool PrepareSamples(FAudioSource& Source, int32 Rate)
{
	if (Rate > 0 && Rate < static_cast<int32>(Source.Wave.SampleRate) && !ResampleAudio(Source, Rate))
	{
		return false;
	}
	if (Source.Signal.IsEmpty())
	{
		// No waveform effects or rate change. Preserve PCM16 verbatim.
		return true;
	}

	float Peak = 1.0f;
	for (float Value : Source.Signal)
	{
		if (!FMath::IsFinite(Value))
		{
			return false;
		}
		Peak = FMath::Max(Peak, FMath::Abs(Value));
	}
	// As in the native cook, normalize across all channels only after
	// resampling. Convert the result by truncating toward zero.
	const float Gain = 1.0f / Peak;
	Source.Samples.SetNumUninitialized(Source.Signal.Num());
	for (int32 Index = 0; Index < Source.Signal.Num(); ++Index)
	{
		Source.Samples[Index] = static_cast<int16>((Source.Signal[Index] * Gain) * PcmScale);
	}
	Source.Signal.Empty();
	return true;
}

/// Records package name fixups for cue tags and native decoder names.
class FSoundResourceWriter final : public FMemoryWriter
{
public:
	explicit FSoundResourceWriter(FResourceArtifact& InArtifact)
	    : FMemoryWriter(InArtifact.Bytes, true), Artifact(InArtifact)
	{
		SetFilterEditorOnly(true);
	}

	using FMemoryWriter::operator<<;
	virtual FArchive& operator<<(FName& Name) override
	{
		const int32 NameIndex = Artifact.Names.AddUnique(Name.GetPlainNameString());
		Artifact.Relocations.Add(
		    FRelocation{static_cast<int32>(Tell()), ERelocation::Name, NameIndex, Name.GetNumber()});
		uint64 Empty = 0;
		Serialize(&Empty, sizeof(Empty));
		return *this;
	}

private:
	FResourceArtifact& Artifact;
};

void WriteInlineMetadata(FArchive& Writer, int32 Bytes, bool bSingleUse)
{
	// Both native loaders derive the inline offset from the current position. They read
	// this compact byte-bulk descriptor when the enclosing package has no bulk map.
	uint32 Flags = BULKDATA_ForceInlinePayload;
	if (bSingleUse)
	{
		Flags |= BULKDATA_SingleUse;
	}
	int64 Offset = 0;
	Writer << Flags << Bytes << Bytes << Offset;
}

bool WriteAudioChunk(FArchive& Writer, TArrayView<uint8> Data, FResourceArtifact* External)
{
	// FStreamedAudioChunk uses bit zero for cooked bytes and bit two
	// for inline data. Neither native wave decoder uses a seek table.
	uint32 ChunkFlags = External ? 1u : 5u;
	int32 Bytes = Data.Num();
	Writer << ChunkFlags;
	if (External)
	{
		auto WriteSamples = [Data](FArchive& Bulk)
		{
			Bulk.Serialize(Data.GetData(), Data.Num());
			return !Bulk.IsError();
		};
		if (!WriteExternalBulk(Writer, *External, Bytes, WriteSamples))
		{
			return false;
		}
	}
	else
	{
		WriteInlineMetadata(Writer, Bytes, false);
		Writer.Serialize(Data.GetData(), Bytes);
	}
	// DataSize and AudioDataSize coincide. Even the last ADPCM block
	// is encoded in full, with the exact frame count in the RIFF header.
	Writer << Bytes << Bytes;
	return !Writer.IsError();
}

bool SerializeSoundWave(FAudioSource& Source, const FModPlatformProfile& Profile, FResourceArtifact& Artifact)
{
	// UE reads a format container when the host disables streaming.
	// Choose this before encoding since ADPCM block order also changes.
	if (!Profile.bAudioStreaming)
	{
		Source.Wave.ForceInline = 1;
	}
	FEncodedWave Encoded;
	const TArrayView<uint8> Payload = EncodeWave(Source.Wave, Source.Samples, Encoded);
	if (Source.Wave.Coding == ECoding::Adpcm)
	{
		Source.Samples.Empty();
	}
	if (Encoded.Header.IsEmpty() || Encoded.Alignment <= 0 || Payload.IsEmpty() || Payload.Num() > MaxSampleBytes ||
	    Payload.Num() % Encoded.Alignment)
	{
		return false;
	}

	FSoundResourceWriter Writer(Artifact);
	uint32 Cooked = 1;
	Writer << Cooked << Source.Wave.CueCount;
	for (FSoundWaveCuePoint& Cue : Source.Markers)
	{
		// This native struct contains only primitives and strings. Its registered schema
		// was initialized on the game thread during platform capture.
		FSoundWaveCuePoint::StaticStruct()->SerializeItem(Writer, &Cue, nullptr);
	}
	if (Writer.IsError())
	{
		return false;
	}

	FString Format = Source.Wave.Coding == ECoding::Adpcm ? TEXT("ADPCM") : TEXT("PCM");
	if (Source.Wave.ForceInline)
	{
		// FFormatContainer's key includes the exact suffix used by GetCompressedData.
		Format += Profile.AudioFormatSuffix;
		FName FormatName(*Format);
		int32 FormatCount = 1;
		Writer << FormatCount << FormatName;
		const int32 Bytes = Encoded.Header.Num() + Payload.Num();
		const int64 Total = Writer.Tell() + 20 + Bytes + 16;
		if (Total > MaxSectionSize)
		{
			return false;
		}
		Artifact.Bytes.Reserve(static_cast<int32>(Total));
		WriteInlineMetadata(Writer, Bytes, true);
		Writer.Serialize(Encoded.Header.GetData(), Encoded.Header.Num());
		Writer.Serialize(Payload.GetData(), Payload.Num());
		Writer << Source.Wave.SourceId;
	}
	else
	{
		const int32 ChunkSize = Profile.AudioChunkSize - Profile.AudioChunkSize % Encoded.Alignment;
		if (ChunkSize <= 0)
		{
			return false;
		}
		// Chunk zero is the resident RIFF header. Each external chunk
		// starts at a PCM frame or a complete set of ADPCM channel blocks.
		int32 Chunks = 1 + FMath::DivideAndRoundUp(Payload.Num(), ChunkSize);
		FName FormatName(*Format);
		Writer << Source.Wave.SourceId << Chunks << FormatName;
		// Each chunk stores flags, a compact bulk header and two sizes.
		const int64 InlineBytes = Writer.Tell() + Encoded.Header.Num() + 32ll * Chunks;
		if (InlineBytes > MaxSectionSize - Payload.Num())
		{
			return false;
		}
		Artifact.Bytes.Reserve(static_cast<int32>(InlineBytes));
		Artifact.Bulk.Reserve(Payload.Num());
		Artifact.BulkOffsets.Reserve(Chunks - 1);
		if (!WriteAudioChunk(Writer, Encoded.Header, nullptr))
		{
			return false;
		}
		for (int32 Offset = 0; Offset < Payload.Num(); Offset += ChunkSize)
		{
			const int32 Bytes = FMath::Min(Payload.Num() - Offset, ChunkSize);
			if (!WriteAudioChunk(Writer, Payload.Slice(Offset, Bytes), &Artifact))
			{
				return false;
			}
		}
		if (Artifact.Bulk.Num() != Payload.Num() || Artifact.BulkOffsets.Num() != Chunks - 1)
		{
			return false;
		}
	}
	return !Writer.IsError() && Writer.Tell() == Writer.TotalSize();
}
} // namespace

void CaptureAudioProfile(FModPlatformProfile& Profile)
{
	Profile.AudioChunkSize = 0;
	Profile.AudioFormatSuffix.Reset();
	Profile.AudioSampleRates.Reset();
	// A bus uses the same native reader as a wave but needs no decoder.
	// Capture its stream decision before probing any sample codecs.
	Profile.bAudioStreaming = FPlatformProperties::SupportsAudioStreaming();
#if WITH_EDITOR
	const IConsoleVariable* Override =
	    IConsoleManager::Get().FindConsoleVariable(TEXT("au.editor.ForceAudioNonStreaming"));
	if ((GIsEditor && Override && Override->GetInt() != 0) ||
	    FParse::Param(FCommandLine::Get(), TEXT("SoundWaveDataHasStreamingDisabled")))
	{
		Profile.bAudioStreaming = false;
	}
#endif
	const FPlatformAudioCookOverrides* Settings = FPlatformCompressionUtilities::GetCookOverrides();
	if (!Settings || FPlatformProperties::IsServerOnly())
	{
		return;
	}
	if (FApp::CanEverRenderAudio())
	{
		const IAudioInfoFactoryRegistry& Registry = IAudioInfoFactoryRegistry::Get();
		if (!Registry.Find(TEXT("PCM")) || !Registry.Find(TEXT("ADPCM")))
		{
			return;
		}
	}
	FSoundWaveCuePoint::StaticStruct();
	FPlatformAudioCookOverrides::GetHashSuffix(Settings, Profile.AudioFormatSuffix);
	for (int32 Index = 0; Index < RateLevels; ++Index)
	{
		const float Rate = FPlatformCompressionUtilities::GetTargetSampleRateForPlatform(
		    static_cast<ESoundwaveSampleRateSettings>(Index));
		if (!FMath::IsFinite(Rate) || Rate > 384000 || (Rate > 0 && (Rate < 1000 || Rate != FMath::FloorToFloat(Rate))))
		{
			return;
		}
		Profile.AudioSampleRates.Add(Rate > 0 ? static_cast<int32>(Rate) : 0);
	}
	const int32 LimitKB = Settings->StreamCachingSettings.MaxChunkSizeOverrideKB;
	Profile.AudioChunkSize = LimitKB > 0 ? FMath::Min(LimitKB, 256) * 1024 : 256 * 1024;
}

bool BuildSourceBus(const FResourceSlot& Slot, const FModPlatformProfile& Profile, FResourceArtifact& Out,
                    FString& Error)
{
	Sound::FSourceBusHeader Bus;
	if (!Bus.Read(Slot))
	{
		Error = TEXT("Invalid SoundSourceBus descriptor.");
		return false;
	}

	// USoundSourceBus overrides the cue and streamed data serializers
	// with empty implementations. Only inline loaders read a container.
	FResourceArtifact Artifact;
	FMemoryWriter Writer(Artifact.Bytes, true);
	uint32 Cooked = 1;
	Writer << Cooked;
	if (!Profile.bAudioStreaming)
	{
		int32 Formats = 0;
		Writer << Formats;
	}
	Writer << Bus.SourceId;
	if (Writer.IsError())
	{
		Error = TEXT("Unable to serialize the native SoundSourceBus header.");
		return false;
	}
	Out = MoveTemp(Artifact);
	return true;
}

bool BuildAudio(const FResourceSlot& Slot, const FModPlatformProfile& Profile, FResourceArtifact& Out, FString& Error)
{
	if (Profile.AudioChunkSize <= 0 || Profile.AudioChunkSize > 256 * 1024 ||
	    Profile.AudioSampleRates.Num() != RateLevels || Profile.AudioFormatSuffix.IsEmpty() ||
	    Profile.AudioFormatSuffix.Len() + 5 >= NAME_SIZE)
	{
		Error = TEXT("The host audio decoder or native stream layout is unavailable.");
		return false;
	}
	FAudioSource Source;
	if (!Slot.Kind.Equals(TEXT("Audio"), ESearchCase::CaseSensitive) || !Slot.Dependencies.IsEmpty() ||
	    !ReadAudioSource(Slot, Source))
	{
		Error = TEXT("Invalid portable SoundWave samples or cue metadata.");
		return false;
	}
	if (!PrepareSamples(Source, Profile.AudioSampleRates[Source.Wave.RateLevel]))
	{
		Error = TEXT("Failed to prepare SoundWave samples at the host playback rate.");
		return false;
	}
	FResourceArtifact Artifact;
	if (!SerializeSoundWave(Source, Profile, Artifact))
	{
		Error = TEXT("Could not write the native SoundWave format or streaming chunks.");
		return false;
	}
	Out = MoveTemp(Artifact);
	return true;
}
} // namespace ModContent
