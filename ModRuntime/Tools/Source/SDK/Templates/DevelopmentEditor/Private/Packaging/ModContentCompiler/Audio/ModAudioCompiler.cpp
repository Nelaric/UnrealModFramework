// Copyright (c) 2026 Nelaric Contributors
/** @file ModAudioCompiler.cpp
 * @brief Captures SoundWave source semantics without running a platform audio
 * cook.
 */
#include "ModAudioCompiler.h"

#include "Audio/ModAudioFormat.h"
#include "Audio.h"
#include "Containers/StringConv.h"
#include "Serialization/MemoryWriter.h"
#include "Sound/SoundWave.h"
#include "UObject/FrameworkObjectVersion.h"
#include "UObject/UE5MainStreamObjectVersion.h"
#include "UObject/UnrealType.h"

namespace Mod::Editor
{
namespace
{
using namespace ModContent::Sound;

// Validate the per-channel slices before invoking the engine's multichannel import routine.
// That routine relies on matching offsets and sizes and asserts on an invalid speaker array.
bool ValidWaveSource(const USoundWave& Wave)
{
	const int64 Bytes = Wave.RawData.GetPayloadSize();
	if (Bytes <= 0 || Bytes > MaxSampleBytes || Wave.NumChannels <= 0 || Wave.NumChannels > 8)
	{
		return false;
	}
	if (Wave.NumChannels <= 2)
	{
		return true;
	}
	if (Wave.ChannelOffsets.Num() != SPEAKER_Count || Wave.ChannelSizes.Num() != SPEAKER_Count)
	{
		return false;
	}
	int32 Count = 0;
	for (int32 Channel = 0; Channel < SPEAKER_Count; ++Channel)
	{
		const int32 Size = Wave.ChannelSizes[Channel];
		if (Size != 0)
		{
			if (Size < 0 || Wave.ChannelOffsets[Channel] < 0 || Wave.ChannelOffsets[Channel] > Bytes - Size)
			{
				return false;
			}
			++Count;
		}
	}
	return Count == Wave.NumChannels;
}

bool ApplyWaveEdits(const USoundWave& Wave, uint32 Rate, TArray<uint8>& Samples)
{
	const TArray<Audio::FTransformationPtr> Edits = Wave.CreateTransformations();
	if (Edits.IsEmpty())
	{
		return true;
	}

	Audio::FAlignedFloatBuffer Buffer;
	Buffer.SetNumUninitialized(Samples.Num() / 2);
	for (int32 Index = 0; Index < Buffer.Num(); ++Index)
	{
		int16 Sample;
		FMemory::Memcpy(&Sample, Samples.GetData() + 2 * Index, sizeof(Sample));
		Buffer[Index] = static_cast<float>(Sample) / 32768.0f;
	}
	Audio::FWaveformTransformationWaveInfo Edit;
	Edit.Audio = &Buffer;
	Edit.SampleRate = static_cast<float>(Rate);
	Edit.NumChannels = Wave.NumChannels;
	for (const Audio::FTransformationPtr& Transform : Edits)
	{
		if (!Transform)
		{
			return false;
		}
		Transform->ProcessAudio(Edit);
		// Edits may trim samples but may not invalidate the wave's reflected playback layout.
		if (Edit.Audio != &Buffer || Edit.SampleRate != static_cast<float>(Rate) ||
		    Edit.NumChannels != Wave.NumChannels || Buffer.IsEmpty() || Buffer.Num() > MaxSampleBytes / 2 ||
		    Buffer.Num() % Wave.NumChannels != 0)
		{
			return false;
		}
	}
	float Peak = 1.0f;
	for (float Value : Buffer)
	{
		if (!FMath::IsFinite(Value))
		{
			return false;
		}
		Peak = FMath::Max(Peak, FMath::Abs(Value));
	}
	const float Gain = 32768.0f / Peak;
	Samples.SetNumUninitialized(Buffer.Num() * 2);
	for (int32 Index = 0; Index < Buffer.Num(); ++Index)
	{
		const int16 Sample = static_cast<int16>(FMath::Clamp(FMath::RoundToInt(Buffer[Index] * Gain), -32768, 32767));
		FMemory::Memcpy(Samples.GetData() + 2 * Index, &Sample, sizeof(Sample));
	}
	return true;
}

bool WriteWaveSource(const USoundWave& Wave, FWaveHeader& Header, TArray<uint8>& Samples, TArray<uint8>& Out)
{
	const TArray<FSoundWaveCuePoint> Markers =
	    Wave.GetCuePointsScaledForSampleRate(static_cast<float>(Header.SampleRate));
	Header.SourceId = Wave.CompressedDataGuid;
	Header.Frames = Samples.Num() / (Header.Channels * 2);
	Header.RateLevel = static_cast<uint8>(Wave.SampleRateQuality);
	Header.CueCount = Markers.Num();
	Header.ForceInline = Wave.LoadingBehavior == ESoundWaveLoadingBehavior::ForceInline;
	// Third-party codecs are not required by the player. Store original samples and keep
	// the requested block coding only for waves that explicitly opt into ADPCM.
	Header.Coding = Wave.GetSoundAssetCompressionTypeEnum() == ESoundAssetCompressionType::ADPCM &&
	                        Wave.GetCompressionQuality() < 100
	                    ? ECoding::Adpcm
	                    : ECoding::Pcm;
	if (!Header.IsValid())
	{
		return false;
	}

	FMemoryWriter Writer(Out, true);
	Header.Serialize(Writer);
	for (const FSoundWaveCuePoint& Marker : Markers)
	{
		if (Marker.Label.Len() > MaxLabelBytes || Marker.Label.Len() != FCString::Strlen(*Marker.Label))
		{
			return false;
		}
		const FTCHARToUTF8 Label(*Marker.Label);
		FCueHeader Cue{Marker.CuePointID, Marker.FramePosition, Marker.FrameLength,
		               static_cast<uint8>(Marker.IsLoopRegion()), Label.Length()};
		if (!Cue.IsValid(Header.Frames))
		{
			return false;
		}
		Cue.Serialize(Writer);
		Writer.Serialize(const_cast<ANSICHAR*>(Label.Get()), Label.Length());
	}
	Writer.Serialize(Samples.GetData(), Samples.Num());
	return !Writer.IsError();
}
} // namespace

bool CompileAudio(UObject& Object, FArchive& Properties, TFunctionRef<bool(ModContent::FResourceSlot&&)> AddResource,
                  FString& Error)
{
	USoundWave* Wave = Cast<USoundWave>(&Object);
	if (!Wave || Wave->GetClass() != USoundWave::StaticClass() || Wave->IsTemplate() ||
	    Wave->IsProcedurallyGenerated() || Wave->IsCloudStreamingEnabled() || !ValidWaveSource(*Wave))
	{
		Error = TEXT("A portable SoundWave requires a complete, locally imported audio source.");
		return false;
	}

	FWaveHeader Header;
	TArray<uint8> Samples;
	const FIntProperty* Rate = FindFProperty<FIntProperty>(USoundWave::StaticClass(), TEXT("SampleRate"));
	if (!Wave->GetImportedSoundWaveData(Samples, Header.SampleRate, Header.Channels) ||
	    Header.Channels != Wave->NumChannels || !Rate ||
	    Rate->GetPropertyValue_InContainer(Wave) != static_cast<int32>(Header.SampleRate) || Samples.IsEmpty() ||
	    Samples.Num() > MaxSampleBytes || Samples.Num() % (Header.Channels * 2) != 0 ||
	    !ApplyWaveEdits(*Wave, Header.SampleRate, Samples))
	{
		Error = TEXT(
		    "The SoundWave channel layout, source rate or edit chain is inconsistent with its playback properties.");
		return false;
	}

	ModContent::FResourceSlot Slot;
	Slot.Kind = TEXT("Audio");
	Slot.Version = ModContent::Sound::Version;
	if (!WriteWaveSource(*Wave, Header, Samples, Slot.Input))
	{
		Error = TEXT("The SoundWave input or its cue regions exceed the audio protocol bounds.");
		return false;
	}

	// The base class writes tagged properties. Everything after that point belongs to the
	// target audio codec, including the cooked flags, cue positions and compressed-data GUID.
	Wave->USoundBase::Serialize(Properties);
	Properties.UsingCustomVersion(FFrameworkObjectVersion::GUID);
	Properties.UsingCustomVersion(FUE5MainStreamObjectVersion::GUID);
	if (Properties.IsError() || !AddResource(MoveTemp(Slot)))
	{
		if (Error.IsEmpty())
		{
			Error = TEXT("Unable to serialize the SoundWave properties or register its audio resource.");
		}
		return false;
	}
	return true;
}
} // namespace Mod::Editor
