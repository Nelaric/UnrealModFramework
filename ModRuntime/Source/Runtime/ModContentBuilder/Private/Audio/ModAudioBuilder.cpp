// Copyright (c) 2026 Nelaric Contributors
/** @file ModAudioBuilder.cpp
 * @brief Materializes SoundWave stream chunks and inline formats for a cooked
 * UE game.
 */
#include "ModAudioBuilder.h"

#include "ModAudioEncoding.h"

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

/// Target playback metadata and signed, interleaved PCM16 samples.
struct FAudioSource
{
	FWaveHeader Wave;
	TArray<FSoundWaveCuePoint> Markers;
	TArray<int16> Samples;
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
	if (Reader.IsError() || !Source.Wave.IsValid())
	{
		return false;
	}
	const int32 Samples = Source.Wave.Frames * Source.Wave.Channels;
	const int32 SampleBytes = Samples * 2;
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
	Source.Samples.SetNumUninitialized(Samples);
	Reader.Serialize(Source.Samples.GetData(), SampleBytes);
	return !Reader.IsError();
}

bool ResampleAudio(FAudioSource& Source, int32 Rate)
{
	FWaveHeader& Wave = Source.Wave;
	if (Rate <= 0 || Rate >= static_cast<int32>(Wave.SampleRate))
	{
		return true;
	}
	if (Rate < 1000 || Wave.SampleRate > static_cast<uint32>(Rate) * 256)
	{
		return false;
	}
	Audio::VectorOps::FAlignedFloatBuffer Input;
	Input.SetNumUninitialized(Source.Samples.Num());
	for (int32 Index = 0; Index < Input.Num(); ++Index)
	{
		Input[Index] = static_cast<float>(Source.Samples[Index]) / 32768.0f;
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
	Source.Samples.SetNumUninitialized(Result.OutputFramesGenerated * Wave.Channels);
	float Peak = 1.0f;
	for (int32 Index = 0; Index < Source.Samples.Num(); ++Index)
	{
		if (!FMath::IsFinite(Buffer[Index]))
		{
			return false;
		}
		Peak = FMath::Max(Peak, FMath::Abs(Buffer[Index]));
	}
	const float Gain = 32768.0f / Peak;
	for (int32 Index = 0; Index < Source.Samples.Num(); ++Index)
	{
		Source.Samples[Index] =
		    static_cast<int16>(FMath::Clamp(FMath::RoundToInt(Buffer[Index] * Gain), -32768, 32767));
	}
	for (FSoundWaveCuePoint& Marker : Source.Markers)
	{
		// Round both endpoints from the source domain to keep adjacent regions gap-free.
		const int64 End = (Marker.FramePosition + Marker.FrameLength) * Rate / Wave.SampleRate;
		Marker.FramePosition =
		    FMath::Min<int64>(Marker.FramePosition * Rate / Wave.SampleRate, Result.OutputFramesGenerated);
		Marker.FrameLength = FMath::Min<int64>(End, Result.OutputFramesGenerated) - Marker.FramePosition;
	}
	Wave.Frames = Result.OutputFramesGenerated;
	Wave.SampleRate = Rate;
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

void WriteAudioChunk(FArchive& Writer, uint8* Data, int32 Bytes)
{
	uint32 ChunkFlags = 1u | 4u; // Cooked, inline, no codec seek table.
	Writer << ChunkFlags;
	WriteInlineMetadata(Writer, Bytes, false);
	Writer.Serialize(Data, Bytes);
	// No padding between frames, so physical and useful audio bytes are equal.
	Writer << Bytes << Bytes;
}

bool SerializeSoundWave(FAudioSource& Source, FEncodedWave& Encoded, const FModPlatformProfile& Profile,
                        FResourceArtifact& Artifact)
{
	FSoundResourceWriter Writer(Artifact);
	uint32 Cooked = 1;
	Writer << Cooked << Source.Wave.CueCount;
	for (FSoundWaveCuePoint& Cue : Source.Markers)
	{
		// This native struct contains only primitives and strings. Its registered schema
		// was initialized on the game thread during platform capture.
		FSoundWaveCuePoint::StaticStruct()->SerializeItem(Writer, &Cue, nullptr);
	}

	FString Format = Source.Wave.Coding == ECoding::Adpcm ? TEXT("ADPCM") : TEXT("PCM");
	if (Source.Wave.ForceInline)
	{
		// FFormatContainer's key includes the exact suffix used by GetCompressedData.
		Format += Profile.AudioFormatSuffix;
		FName FormatName(*Format);
		int32 FormatCount = 1;
		Writer << FormatCount << FormatName;
		WriteInlineMetadata(Writer, Encoded.Header.Num() + Encoded.Samples.Num(), true);
		Writer.Serialize(Encoded.Header.GetData(), Encoded.Header.Num());
		Writer.Serialize(Encoded.Samples.GetData(), Encoded.Samples.Num());
		Writer << Source.Wave.SourceId;
	}
	else
	{
		const int32 ChunkSize = Profile.AudioChunkSize - Profile.AudioChunkSize % Encoded.Alignment;
		if (ChunkSize <= 0)
		{
			return false;
		}
		// The zeroth chunk carries only the decoder header. Later chunks never split a
		// PCM frame or a set of simultaneous ADPCM channel blocks.
		int32 Chunks = 1 + FMath::DivideAndRoundUp(Encoded.Samples.Num(), ChunkSize);
		FName FormatName(*Format);
		Writer << Source.Wave.SourceId << Chunks << FormatName;
		WriteAudioChunk(Writer, Encoded.Header.GetData(), Encoded.Header.Num());
		for (int32 Offset = 0; Offset < Encoded.Samples.Num(); Offset += ChunkSize)
		{
			WriteAudioChunk(Writer, Encoded.Samples.GetData() + Offset,
			                FMath::Min(Encoded.Samples.Num() - Offset, ChunkSize));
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
	if (!Settings || !Profile.bAudioStreaming || FPlatformProperties::IsServerOnly())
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
	if (!Slot.Kind.Equals(TEXT("Audio"), ESearchCase::CaseSensitive) || Slot.Version != Sound::Version ||
	    !Slot.Dependencies.IsEmpty() || !ReadAudioSource(Slot, Source))
	{
		Error = TEXT("Invalid portable SoundWave samples or cue metadata.");
		return false;
	}
	if (!ResampleAudio(Source, Profile.AudioSampleRates[Source.Wave.RateLevel]))
	{
		Error = TEXT("Failed to resample the SoundWave to the host's sample rate.");
		return false;
	}
	FEncodedWave Encoded;
	EncodeWave(Source.Wave, Source.Samples, Encoded);
	FResourceArtifact Artifact;
	if (!SerializeSoundWave(Source, Encoded, Profile, Artifact))
	{
		Error = TEXT("Could not write the native SoundWave format or streaming chunks.");
		return false;
	}
	Out = MoveTemp(Artifact);
	return true;
}
} // namespace ModContent
