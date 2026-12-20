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
#include "Sound/SoundClass.h"
#include "Sound/SoundSourceBus.h"
#include "Sound/SoundWave.h"
#include "UObject/FrameworkObjectVersion.h"
#include "UObject/UE5MainStreamObjectVersion.h"
#include "UObject/UnrealType.h"

namespace Mod::Editor
{
namespace
{
using namespace ModContent::Sound;

bool WriteSourceBus(const USoundSourceBus& Bus, ModContent::FResourceSlot& Slot)
{
	if (!Bus.bIsSourceBus || Bus.RawData.GetPayloadSize() != 0 || !FMath::IsFinite(Bus.SourceBusDuration) ||
	    Bus.SourceBusDuration < 0 || Bus.SourceBusChannels > ESourceBusChannels::Stereo ||
	    Bus.NumChannels != 1 + static_cast<int32>(Bus.SourceBusChannels) ||
	    Bus.LoadingBehavior > ESoundWaveLoadingBehavior::ForceInline)
	{
		return false;
	}

	// The mixer provides the frames. Only the native identity goes
	// into the platform-independent bus description.
	Slot.Kind = SourceBusKind;
	Slot.Version = SourceBusVersion;
	FSourceBusHeader Header;
	Header.SourceId = Bus.CompressedDataGuid;
	FMemoryWriter Writer(Slot.Input, true);
	Header.Serialize(Writer);
	return !Writer.IsError();
}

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

bool ApplyWaveEdits(const USoundWave& Wave, uint32 Rate, TArray<uint8>& Samples, Audio::FAlignedFloatBuffer& Buffer)
{
	const TArray<Audio::FTransformationPtr> Edits = Wave.CreateTransformations();
	if (Edits.IsEmpty())
	{
		return true;
	}

	Buffer.SetNumUninitialized(Samples.Num() / 2);
	for (int32 Index = 0; Index < Buffer.Num(); ++Index)
	{
		int16 Sample;
		FMemory::Memcpy(&Sample, Samples.GetData() + 2 * Index, sizeof(Sample));
		Buffer[Index] = static_cast<float>(Sample) / PcmScale;
	}
	Samples.Empty();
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
	// Keep the edited signal intact. A target may need to resample it
	// before measuring the peak and performing the only PCM conversion.
	for (float Value : Buffer)
	{
		if (!FMath::IsFinite(Value))
		{
			return false;
		}
	}
	return true;
}

// SoundClass settings are editor-only. Preserve the policy at its
// point of definition and leave platform choice to the host game.
bool CaptureFirstChunk(const USoundWave& Wave, FWaveHeader& Header)
{
	using ELoad = ESoundWaveLoadingBehavior;
	ELoad Mode = Wave.LoadingBehavior;
	const FPerPlatformFloat* Length = &Wave.SizeOfFirstAudioChunkInSeconds;
	if (Mode == ELoad::Inherited)
	{
		TSet<const USoundClass*> Visited;
		for (const USoundClass* Class = Wave.SoundClassObject.Get(); Class; Class = Class->ParentClass.Get())
		{
			if (!IsValid(Class) || Visited.Contains(Class))
			{
				return false;
			}
			Visited.Add(Class);
			Mode = Class->Properties.LoadingBehavior;
			if (Mode != ELoad::Inherited)
			{
				Length = &Class->Properties.SizeOfFirstAudioChunkInSeconds;
				break;
			}
		}
	}
	if (Mode == ELoad::Inherited)
	{
		Header.FirstChunk = EFirstChunk::Host;
	}
	else if (Mode == ELoad::RetainOnLoad || Mode == ELoad::PrimeOnLoad)
	{
		Header.FirstChunk = EFirstChunk::Preload;
		for (int32 I = 0; I < UE_ARRAY_COUNT(AudioPlatforms); ++I)
		{
			const float Value = Length->GetValueForPlatform(FName(AudioPlatforms[I]));
			if (!FMath::IsFinite(Value))
			{
				return false;
			}
			Header.FirstSeconds[I] = FMath::Max(0.f, Value);
		}
	}
	return true;
}

bool WriteWaveSource(const USoundWave& Wave, FWaveHeader& Header, TArrayView<uint8> Data,
                     ModContent::FResourceSlot& Slot)
{
	const TArray<FSoundWaveCuePoint> Markers =
	    Wave.GetCuePointsScaledForSampleRate(static_cast<float>(Header.SampleRate));
	Header.SourceId = Wave.CompressedDataGuid;
	Header.RateLevel = static_cast<uint8>(Wave.SampleRateQuality);
	Header.CueCount = Markers.Num();
	Header.ForceInline = Wave.LoadingBehavior == ESoundWaveLoadingBehavior::ForceInline;
	const auto Compression = Wave.GetSoundAssetCompressionTypeEnum();
	if (Compression == ESoundAssetCompressionType::Opus || Compression == ESoundAssetCompressionType::ProjectDefined)
	{
		Header.Coding = Compression == ESoundAssetCompressionType::Opus ? ECoding::Opus : ECoding::Project;
		Header.Quality = static_cast<uint8>(FMath::Clamp(Wave.GetCompressionQuality(), 1, 100));
		Slot.Version = IsEdited(Slot.Version) ? EditedCodecVersion : CodecVersion;
		if (!CaptureFirstChunk(Wave, Header))
		{
			return false;
		}
	}
	else
	{
		// Retain the earlier layouts for PCM and explicit ADPCM assets.
		Header.Coding = Compression == ESoundAssetCompressionType::ADPCM && Wave.GetCompressionQuality() < 100
		                    ? ECoding::Adpcm
		                    : ECoding::Pcm;
	}
	if (Header.SampleBytes(Slot.Version) != Data.Num())
	{
		return false;
	}

	FMemoryWriter Writer(Slot.Input, true);
	Header.Serialize(Writer, Slot.Version);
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
	Writer.Serialize(Data.GetData(), Data.Num());
	return !Writer.IsError();
}

bool CaptureSamples(USoundWave* Wave, ModContent::FResourceSlot& Slot, FString& Error)
{
	if (Wave->GetClass() != USoundWave::StaticClass() || !ValidWaveSource(*Wave))
	{
		Error = TEXT("A portable SoundWave requires a complete, locally imported audio source.");
		return false;
	}

	FWaveHeader Header;
	TArray<uint8> Samples;
	Audio::FAlignedFloatBuffer Edited;
	const FIntProperty* Rate = FindFProperty<FIntProperty>(USoundWave::StaticClass(), TEXT("SampleRate"));
	if (!Wave->GetImportedSoundWaveData(Samples, Header.SampleRate, Header.Channels) ||
	    Header.Channels != Wave->NumChannels || !Rate ||
	    Rate->GetPropertyValue_InContainer(Wave) != static_cast<int32>(Header.SampleRate) || Samples.IsEmpty() ||
	    Samples.Num() > MaxSampleBytes || Samples.Num() % (Header.Channels * 2) != 0 ||
	    !ApplyWaveEdits(*Wave, Header.SampleRate, Samples, Edited))
	{
		Error = TEXT(
		    "The SoundWave channel layout, source rate or edit chain is inconsistent with its playback properties.");
		return false;
	}

	Slot.Kind = TEXT("Audio");
	TArrayView<uint8> Data = MakeArrayView(Samples);
	if (Edited.IsEmpty())
	{
		Slot.Version = ModContent::Sound::Version;
		Header.Frames = Samples.Num() / (Header.Channels * 2);
	}
	else
	{
		Slot.Version = ModContent::Sound::EditedVersion;
		Header.Frames = Edited.Num() / Header.Channels;
		Data =
		    MakeArrayView(reinterpret_cast<uint8*>(Edited.GetData()), Edited.Num() * static_cast<int32>(sizeof(float)));
	}
	if (!WriteWaveSource(*Wave, Header, Data, Slot))
	{
		Error = TEXT("The SoundWave input or its cue regions exceed the audio protocol bounds.");
		return false;
	}

	return true;
}
} // namespace

bool CompileAudio(UObject& Object, FArchive& Properties, TFunctionRef<bool(ModContent::FResourceSlot&&)> AddResource,
                  FString& Error)
{
	USoundWave* Wave = Cast<USoundWave>(&Object);
	if (!Wave || Wave->IsTemplate() || Wave->IsProcedurallyGenerated() || Wave->IsCloudStreamingEnabled())
	{
		Error = TEXT("Audio exports must be local SoundWave or SoundSourceBus assets.");
		return false;
	}

	ModContent::FResourceSlot Slot;
	if (Wave->GetClass() == USoundSourceBus::StaticClass())
	{
		if (!WriteSourceBus(*CastChecked<USoundSourceBus>(Wave), Slot))
		{
			Error = TEXT("Invalid source bus channels, duration, loading policy or sample payload.");
			return false;
		}
	}
	else if (!CaptureSamples(Wave, Slot, Error))
	{
		return false;
	}

	// Preserve tagged SoundBase properties and build the native tail on the host.
	// In UE 5.6 an inline bus attempts to retrieve nonexistent
	// compressed samples from the DDC during playback. Normalize only
	// this unsampled case and restore the original editor value.
	const bool bInlineBus = Wave->GetClass() == USoundSourceBus::StaticClass() &&
	                        Wave->LoadingBehavior == ESoundWaveLoadingBehavior::ForceInline;
	TGuardValue<ESoundWaveLoadingBehavior> Loading(
	    Wave->LoadingBehavior, bInlineBus ? ESoundWaveLoadingBehavior::Inherited : Wave->LoadingBehavior);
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
