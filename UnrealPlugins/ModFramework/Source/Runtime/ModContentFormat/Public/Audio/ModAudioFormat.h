// Copyright (c) 2026 Nelaric Contributors
/** @file ModAudioFormat.h
 * @brief Defines SoundWave source samples, marker records and bounds shared
 * by the SDK and game.
 * @details Interleaved samples are little-endian PCM16 or edited float32.
 * The source has no platform codec headers or target-rate samples.
 */
#pragma once

#include "ModPortableContent.h"
#include "Serialization/MemoryReader.h"

/// SoundWave metadata for the versioned audio resource slot.
namespace ModContent::Sound
{
/// Unmodified PCM16 and existing waves quantized by earlier SDKs.
inline constexpr uint32 Version = 1;
/// Edited float32 samples awaiting target-rate conversion and normalization.
inline constexpr uint32 EditedVersion = 2;
/// PCM16 with codec choice, quality and first chunk settings.
inline constexpr uint32 CodecVersion = 3;
/// Edited float samples with the same target codec settings.
inline constexpr uint32 EditedCodecVersion = 4;

/** @brief Identifies resources awaiting float-to-PCM conversion.
 * @param Revision Audio slot revision.
 * @return True for edited float samples.
 */
inline constexpr bool IsEdited(uint32 Revision)
{
	return Revision == EditedVersion || Revision == EditedCodecVersion;
}

/// Wire order of first chunk lengths from the authoring SDK.
inline constexpr const TCHAR* AudioPlatforms[] = {TEXT("Windows"), TEXT("Linux"), TEXT("Mac"), TEXT("IOS"),
                                                  TEXT("Android")};

/// Scale used by UE's audio cook in both PCM16 conversions.
inline constexpr float PcmScale = 32767.0f;
/// Resource identifier for an unsampled mixer bus.
inline constexpr TCHAR SourceBusKind[] = TEXT("SoundSourceBus");
/// Source bus stream version, independent of sampled wave encodings.
inline constexpr uint32 SourceBusVersion = 1;
/// PCM byte limit before expansion into float buffers.
inline constexpr int32 MaxSampleBytes = 128 * 1024 * 1024;
/// Maximum total number of cue points and loop regions in one wave.
inline constexpr int32 MaxCues = 16384;
/// Maximum length in bytes of one UTF-8 cue label.
inline constexpr int32 MaxLabelBytes = 4096;
/// Number of sample-rate quality settings in the host's sound wave protocol.
inline constexpr int32 RateLevels = 5;

/// Native codecs supported by the SoundWave builder.
enum class ECoding : uint8
{
	/// Encode complete PCM16 frames.
	Pcm,
	/// Encode fixed-size Microsoft ADPCM blocks.
	Adpcm,
	/// Encode Opus when the target has the decoder.
	Opus,
	/// Resolve the game's default compression type at build time.
	Project
};

/// Policy for the first packet-bearing chunk, after the codec header.
enum class EFirstChunk : uint8
{
	/// Leave audio data in the normal streaming path.
	Demand,
	/// The wave or a sound class requests preload or retention.
	Preload,
	/// Defer unresolved loading behavior to the game.
	Host
};

/// Mixer source with no encoded samples, cue points or stream chunks.
struct FSourceBusHeader
{
	/// Native SoundWave identity, including the unassigned zero GUID.
	FGuid SourceId;

	/** @brief Transfers the mixer source without padding.
	 * @param Ar Bounded input or output stream.
	 */
	void Serialize(FArchive& Ar)
	{
		Ar << SourceId;
	}

	/** @brief Reads exactly one source bus descriptor.
	 * @param Slot Resource bound to a native SoundSourceBus.
	 * @return True when the complete descriptor was consumed.
	 */
	bool Read(const FResourceSlot& Slot)
	{
		if (!Slot.Kind.Equals(SourceBusKind, ESearchCase::CaseSensitive) || Slot.Version != SourceBusVersion ||
		    !Slot.Dependencies.IsEmpty())
		{
			return false;
		}
		FMemoryReader Reader(Slot.Input, true);
		Serialize(Reader);
		return !Reader.IsError() && Reader.Tell() == Reader.TotalSize();
	}
};

/// Header followed by cues and Frames times Channels interleaved samples.
struct FWaveHeader
{
	/// Stable identity assigned to the imported wave.
	FGuid SourceId;
	/// Sampling frequency before applying the host ceiling, in Hz.
	uint32 SampleRate = 0;
	/// Sample frames per channel after applying editor waveform transformations.
	int32 Frames = 0;
	/// Channel count in the engine's interleaved speaker order.
	uint16 Channels = 0;
	/// Index into the host sample-rate settings, highest quality first.
	uint8 RateLevel = 0;
	/// Requested decoder family.
	ECoding Coding = ECoding::Pcm;
	/// One for inline playback, zero for native streaming.
	uint8 ForceInline = 0;
	/// Number of markers preceding sample data.
	int32 CueCount = 0;
	/// Authored compression quality before the platform modifier.
	uint8 Quality = 0;
	/// Loading behavior for the first Opus chunk.
	EFirstChunk FirstChunk = EFirstChunk::Demand;
	/// Platform-specific preload duration, zero for the host default.
	float FirstSeconds[UE_ARRAY_COUNT(AudioPlatforms)]{};

	/** @brief Transfers the fields without structure padding or platform-sized
	 * types.
	 * @param Ar Bounded little-endian input or output stream.
	 * @param Revision Audio resource revision.
	 * @post On success, callers can use IsValid to validate all sizes before
	 * allocating.
	 */
	void Serialize(FArchive& Ar, uint32 Revision)
	{
		Ar << SourceId << SampleRate << Frames << Channels << RateLevel << Coding << ForceInline << CueCount;
		if (Revision == CodecVersion || Revision == EditedCodecVersion)
		{
			Ar << Quality << FirstChunk;
			if (FirstChunk == EFirstChunk::Preload)
			{
				for (float& Seconds : FirstSeconds)
				{
					Ar << Seconds;
					if (!FMath::IsFinite(Seconds) || Seconds < 0)
					{
						Ar.SetError();
						return;
					}
				}
			}
		}
	}

	/** @brief Checks supported layouts and ensures that all sample byte counts
	 * fit in the worker budget.
	 * @return True when the header can be used for reading the variable-sized
	 * fields.
	 */
	bool IsValid() const
	{
		return SampleRate >= 1000 && SampleRate <= 384000 && RateLevel < RateLevels && Channels > 0 && Channels <= 8 &&
		       Frames > 0 && Frames <= MaxSampleBytes / (2 * Channels) && CueCount >= 0 && CueCount <= MaxCues &&
		       ForceInline <= 1 && Coding <= ECoding::Project && FirstChunk <= EFirstChunk::Host &&
		       (!ForceInline || FirstChunk == EFirstChunk::Demand);
	}

	/** @brief Computes the byte count for a validated sample layout.
	 * @param StreamVersion SoundWave slot version.
	 * @return Number of sample bytes, or zero for invalid input.
	 */
	int32 SampleBytes(uint32 StreamVersion) const
	{
		const bool bCodec = StreamVersion == CodecVersion || StreamVersion == EditedCodecVersion;
		if (!IsValid() || (!bCodec && StreamVersion != Version && StreamVersion != EditedVersion) ||
		    bCodec != (Coding == ECoding::Opus || Coding == ECoding::Project) ||
		    (bCodec && (Quality == 0 || Quality > 100)))
		{
			return 0;
		}
		return Frames * Channels * (IsEdited(StreamVersion) ? 4 : 2);
	}
};

/// Primitive marker fields, followed by an unterminated UTF-8 label.
struct FCueHeader
{
	/// Original identifier, including the engine's anonymous marker sentinel.
	int32 Id = INDEX_NONE;
	/// Frame offset at the import rate.
	int64 Position = 0;
	/// Frame span at the import rate.
	int64 Length = 0;
	/// One for a loop region, zero for an ordinary marker.
	uint8 IsLoop = 0;
	/// Byte count excluding any terminator.
	int32 LabelBytes = 0;

	/** @brief Transfers only the fixed portion of a marker.
	 * @param Ar Bounded little-endian input or output stream.
	 */
	void Serialize(FArchive& Ar)
	{
		Ar << Id << Position << Length << IsLoop << LabelBytes;
	}

	/** @brief Checks marker placement and label size before consuming the label.
	 * @param Frames Validated frame count at the source rate.
	 * @return True when the marker is wholly contained in the wave.
	 */
	bool IsValid(int32 Frames) const
	{
		return IsLoop <= 1 && Position >= 0 && Position <= Frames && Length >= 0 && Length <= Frames - Position &&
		       LabelBytes >= 0 && LabelBytes <= MaxLabelBytes;
	}
};
/// Wave properties that select the native decoder layout.
struct FWaveProperties
{
	/// Loading policy, inherited when omitted from a delta stream.
	FString LoadingBehavior = TEXT("ESoundWaveLoadingBehavior::Inherited");
	/// Sample-rate tier at which the native object applies the hardware ceiling.
	FString SampleRateQuality = TEXT("ESoundwaveSampleRateSettings::Max");
	/// Number of interleaved channels, zero when absent.
	int32 NumChannels = 0;
	/// Original sample rate, zero when absent.
	int32 SampleRate = 0;

	/** @brief Determines whether the tagged mode selects the encoded layout.
	 * @param ForceInline One for an inline stream or zero for inherited
	 * platform streaming.
	 * @return True for a recognized mode with matching layout.
	 */
	bool MatchesLoadingMode(uint8 ForceInline) const
	{
		static constexpr const TCHAR* Modes[] = {
		    TEXT("ESoundWaveLoadingBehavior::Inherited"), TEXT("ESoundWaveLoadingBehavior::RetainOnLoad"),
		    TEXT("ESoundWaveLoadingBehavior::PrimeOnLoad"), TEXT("ESoundWaveLoadingBehavior::LoadOnDemand"),
		    TEXT("ESoundWaveLoadingBehavior::ForceInline")};
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(Modes); ++Index)
		{
			if (LoadingBehavior.Equals(Modes[Index], ESearchCase::CaseSensitive))
			{
				return (Index == 4) == (ForceInline != 0);
			}
		}
		return false;
	}

	/** @brief Resolves the sample rate tier used by the native wave reader.
	 * @return A host tier or INDEX_NONE for an unrecognized value.
	 */
	int32 RateIndex() const
	{
		static constexpr const TCHAR* Rates[] = {
		    TEXT("ESoundwaveSampleRateSettings::Max"), TEXT("ESoundwaveSampleRateSettings::High"),
		    TEXT("ESoundwaveSampleRateSettings::Medium"), TEXT("ESoundwaveSampleRateSettings::Low"),
		    TEXT("ESoundwaveSampleRateSettings::Min")};
		static_assert(UE_ARRAY_COUNT(Rates) == RateLevels);
		for (int32 Index = 0; Index < RateLevels; ++Index)
		{
			if (SampleRateQuality.Equals(Rates[Index], ESearchCase::CaseSensitive))
			{
				return Index;
			}
		}
		return INDEX_NONE;
	}
};

/** @brief Compares the untrusted slot metadata with its owning object's
 * tagged properties.
 * @param Slot Resource identified by the SoundWave export's final relocation.
 * @param Values Unique, type-checked properties collected from the
 * SoundWave's property stream.
 * @param Error Receives a diagnostic on failure.
 * @return True when the native reader and resource encoder will use the same
 * audio layout.
 */
inline bool ValidateAudioLayout(const FResourceSlot& Slot, const FWaveProperties& Values, FString& Error)
{
	FWaveHeader Header;
	FMemoryReader Reader(Slot.Input, true);
	Header.Serialize(Reader, Slot.Version);
	const int32 Bytes = Header.SampleBytes(Slot.Version);
	if (Slot.Version == CodecVersion || Slot.Version == EditedCodecVersion)
	{
		const bool bPreload = Values.LoadingBehavior == TEXT("ESoundWaveLoadingBehavior::PrimeOnLoad") ||
		                      Values.LoadingBehavior == TEXT("ESoundWaveLoadingBehavior::RetainOnLoad");
		if (Values.LoadingBehavior != TEXT("ESoundWaveLoadingBehavior::Inherited") &&
		    Header.FirstChunk != (bPreload ? EFirstChunk::Preload : EFirstChunk::Demand))
		{
			Error = TEXT("Audio preload settings disagree with the SoundWave loading behavior.");
			return false;
		}
	}
	if (!Slot.Kind.Equals(TEXT("Audio"), ESearchCase::CaseSensitive) || !Slot.Dependencies.IsEmpty() ||
	    Reader.IsError() || !Bytes || Bytes > Reader.TotalSize() - Reader.Tell() ||
	    !Values.MatchesLoadingMode(Header.ForceInline) || Values.RateIndex() != Header.RateLevel ||
	    Values.NumChannels != Header.Channels || Values.SampleRate != static_cast<int32>(Header.SampleRate))
	{
		Error = TEXT("The SoundWave playback properties disagree with the portable audio layout.");
		return false;
	}
	return true;
}
} // namespace ModContent::Sound
