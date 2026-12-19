// Copyright (c) 2026 Nelaric Contributors
/** @file ModAnimationBuilder.cpp
 * @brief Produces a native FCompressedAnimSequence tail from portable track
 * and curve samples.
 * @details Runtime code only. The two engine codecs are private exports of
 * the migrated animation.
 */
#include "ModAnimationBuilder.h"

#include "Animation/AnimCompressionTypes.h"
#include "Animation/ModAnimationFormat.h"
#include "Animation/ModAnimationStreams.h"
#include "AnimationCompression.h"
#include "Containers/StringConv.h"
#include "Curves/RichCurve.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

namespace ModContent
{
namespace
{
/** @brief Selects a native timeline and the exact input ranges that feed it.
 * Legacy grids use a stride. Direct samples are already at the target rate.
 */
struct FTargetSampling
{
	FFrameRate Rate;
	AnimWire::FRateStream Stream;
	int32 Stride = 1;
	int32 SourceKeys = 0;
	int32 Keys = 0;
	bool bDirect = false;

	bool Select(FArchive& Source, const AnimWire::FSequenceHeader& Header, uint32 Version, const FString& Platform)
	{
		const int32 Target =
		    MakeArrayView(PerPlatform::Targets)
		        .IndexOfByPredicate([&Platform](const auto& Entry)
		                            { return Platform.Equals(Entry.Platform, ESearchCase::CaseSensitive); });
		if (Target == INDEX_NONE)
		{
			return false;
		}
		Rate = Header.Rates[Target];
		bDirect = Version == AnimWire::RateVersion;
		if (bDirect)
		{
			// Admission includes unselected rates. Never let a corrupt block
			// become valid just because this game uses a different timeline.
			AnimWire::FRateStream Streams[AnimWire::TargetCount];
			if (!AnimWire::ReadRateStreams(Source, Header, Streams))
			{
				return false;
			}
			SourceKeys = Keys = Header.KeysForTarget(Target);
			Stream = Streams[Target];
		}
		else
		{
			Stride = Header.Stride(Rate);
			if (!Stride)
			{
				return false;
			}
			SourceKeys = Header.Keys;
			Keys = (SourceKeys - 1) / Stride + 1;
			Stream.TrackStart = Source.Tell();
			Stream.TrackEnd = Stream.TrackStart + Header.TrackBytes();
			Stream.CurveStart = Stream.TrackEnd;
			Stream.CurveEnd = Source.TotalSize();
		}
		return !Source.IsError() && Keys >= 2 && int64(Header.Tracks) * Keys * 40 <= AnimWire::MaxBytes &&
		       Stream.TrackStart >= 0 && Stream.TrackStart <= Stream.TrackEnd && Stream.TrackEnd <= Stream.CurveStart &&
		       Stream.CurveStart <= Stream.CurveEnd && Stream.CurveEnd <= Source.TotalSize();
	}
};

// Multi-key rotations retain all four components, including the small W
// values that control root motion near half turns. UE expects 96 bits only
// for a single rotation, independently of the sequence-wide rotation format.
bool ReadSample(FArchive& Source, bool bRotation, FVector4f& Value)
{
	Source << Value.X << Value.Y << Value.Z;
	if (Source.IsError() || !FMath::IsFinite(Value.X) || !FMath::IsFinite(Value.Y) || !FMath::IsFinite(Value.Z))
	{
		return false;
	}
	Value.W = 0;
	if (bRotation)
	{
		Source << Value.W;
		if (Source.IsError() || !FMath::IsFinite(Value.W))
		{
			return false;
		}
		FQuat4f Rotation(Value.X, Value.Y, Value.Z, Value.W);
		if (!Rotation.IsNormalized())
		{
			return false;
		}
		Rotation.Normalize();
		if (Rotation.W < 0)
		{
			Rotation = Rotation * -1.0f;
		}
		Value = FVector4f(Rotation.X, Rotation.Y, Rotation.Z, Rotation.W);
	}
	return true;
}

// UE always reconstructs W for a single key, even with ACF_None. Near
// half turns cancellation in 1 - X² - Y² - Z² can change the rotation.
// Two identical endpoints select the full XYZW decoder at every time.
bool NeedsFullRotation(const FVector4f& Value)
{
	FQuat4f Decoded;
	FQuatFloat96NoW(Value.X, Value.Y, Value.Z).ToQuat(Decoded);
	return FMath::Abs(Decoded.W - Value.W) > 1.e-6f;
}

bool CompressChannel(FArchive& Source, const FTargetSampling& Sampling, uint8 Mask, uint8 Channel,
                     TArray<int32>& Offsets, TArray<uint8>& Bytes)
{
	const bool bRotation = Channel == AnimWire::DenseRotation;
	const int32 InputKeys = (Mask & Channel) ? Sampling.SourceKeys : 1;
	const int32 Start = Bytes.Num();
	FVector4f First(0, 0, 0, 0);
	bool bConstant = true;
	FMemoryWriter Writer(Bytes, true, true);
	for (int32 Key = 0; Key < InputKeys; ++Key)
	{
		// Validate even samples omitted by this target. Otherwise a malformed
		// input could pass admission only on platforms with a lower frame rate.
		FVector4f Value;
		if (!ReadSample(Source, bRotation, Value))
		{
			return false;
		}
		if (Key % Sampling.Stride != 0)
		{
			continue;
		}
		if (Key == 0)
		{
			First = Value;
		}
		else if (Value != First)
		{
			bConstant = false;
		}
		Writer << Value.X << Value.Y << Value.Z;
		if (bRotation)
		{
			Writer << Value.W;
		}
	}
	int32 OutputKeys = Sampling.Keys;
	if (bConstant)
	{
		if (bRotation && NeedsFullRotation(First))
		{
			OutputKeys = 2;
			if (InputKeys == 1)
			{
				Writer << First.X << First.Y << First.Z << First.W;
			}
			Bytes.SetNum(Start + 8 * sizeof(float), EAllowShrinking::No);
		}
		else
		{
			OutputKeys = 1;
			Bytes.SetNum(Start + 3 * sizeof(float), EAllowShrinking::No);
		}
	}
	Offsets.Add(Start);
	Offsets.Add(OutputKeys);
	return !Writer.IsError();
}

bool BuildTracks(FArchive& Source, const AnimWire::FSequenceHeader& Header, const FTargetSampling& Sampling,
                 FUECompressedAnimDataMutable& Bones, TArray<FTrackToSkeletonMap>& Map)
{
	Bones.CompressedNumberOfKeys = Sampling.Keys;
	Bones.KeyEncodingFormat = AKF_ConstantKeyLerp;
	Bones.TranslationCompressionFormat = ACF_None;
	Bones.RotationCompressionFormat = ACF_None;
	Bones.ScaleCompressionFormat = ACF_None;
	Bones.CompressedTrackOffsets.Reserve(Header.Tracks * 4);
	Bones.CompressedScaleOffsets.OffsetData.Reserve(Header.Tracks * 2);
	Map.Reserve(Header.Tracks);
	int32 Previous = INDEX_NONE;
	for (int32 Track = 0; Track < Header.Tracks; ++Track)
	{
		int32 Bone = INDEX_NONE;
		Source << Bone;
		uint8 Mask = AnimWire::DenseChannels;
		if (Sampling.bDirect)
		{
			Source << Mask;
		}
		if (Source.IsError() || (Mask & ~AnimWire::DenseChannels) || Bone <= Previous || Bone >= Header.Bones ||
		    (Track == 0 && (Bone == 0) != ((Header.Flags & AnimWire::RootTrack) != 0)) ||
		    !CompressChannel(Source, Sampling, Mask, AnimWire::DenseTranslation, Bones.CompressedTrackOffsets,
		                     Bones.CompressedByteStream) ||
		    !CompressChannel(Source, Sampling, Mask, AnimWire::DenseRotation, Bones.CompressedTrackOffsets,
		                     Bones.CompressedByteStream) ||
		    !CompressChannel(Source, Sampling, Mask, AnimWire::DenseScale, Bones.CompressedScaleOffsets.OffsetData,
		                     Bones.CompressedByteStream))
		{
			return false;
		}
		Map.Emplace(Bone);
		Previous = Bone;
	}
	return !Source.IsError();
}

bool ReadText(FArchive& Source, FString& Out)
{
	int32 Count = 0;
	Source << Count;
	if (Count <= 0 || Count > 4096 || Count > Source.TotalSize() - Source.Tell())
	{
		return false;
	}
	ANSICHAR Buffer[4096];
	Source.Serialize(Buffer, Count);
	if (Source.IsError())
	{
		return false;
	}
	const FUTF8ToTCHAR Wide(Buffer, Count);
	Out = FString(Wide.Length(), Wide.Get());
	for (TCHAR Ch : Out)
	{
		if (Ch < 32 || Ch == 127)
		{
			return false;
		}
	}
	const FTCHARToUTF8 RoundTrip(*Out);
	return RoundTrip.Length() == Count && FMemory::Memcmp(RoundTrip.Get(), Buffer, Count) == 0;
}

bool ReadCurve(FArchive& Source, FRichCurve& Curve)
{
	uint8 Pre = 0, Post = 0;
	int32 Count = 0;
	Source << Curve.DefaultValue << Pre << Post << Count;
	if (Source.IsError() || !FMath::IsFinite(Curve.DefaultValue) || Pre > RCCE_None || Post > RCCE_None || Count < 0 ||
	    Count > AnimWire::MaxSamples || Count * 26LL > Source.TotalSize() - Source.Tell())
	{
		return false;
	}
	Curve.PreInfinityExtrap = static_cast<ERichCurveExtrapolation>(Pre);
	Curve.PostInfinityExtrap = static_cast<ERichCurveExtrapolation>(Post);
	Curve.Keys.Reserve(Count);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		AnimWire::FCurveSample Sample;
		if (!Sample.Serialize(Source) || Sample.Interpolation > RCIM_Cubic || Sample.WeightMode > RCTWM_WeightedBoth ||
		    (Index > 0 && Sample.Time <= Curve.Keys.Last().Time))
		{
			return false;
		}
		FRichCurveKey& Key = Curve.Keys.AddDefaulted_GetRef();
		Key.Time = Sample.Time;
		Key.Value = Sample.Value;
		Key.ArriveTangent = Sample.Arrive;
		Key.LeaveTangent = Sample.Leave;
		Key.ArriveTangentWeight = Sample.ArriveWeight;
		Key.LeaveTangentWeight = Sample.LeaveWeight;
		Key.InterpMode = static_cast<ERichCurveInterpMode>(Sample.Interpolation);
		Key.TangentWeightMode = static_cast<ERichCurveTangentWeightMode>(Sample.WeightMode);
	}
	return true;
}

// Only additive delta curves are generated by per-frame pose evaluation.
// Ordinary rich curves retain their authored times, tangents and extrapolation.
bool ResampleAdditiveCurve(FRichCurve& Curve, const FTargetSampling& Sampling)
{
	if (Curve.Keys.IsEmpty() || Sampling.Stride == 1)
	{
		return true;
	}
	const double End = Sampling.Rate.AsSeconds(Sampling.Keys - 1);
	if (Curve.Keys[0].Time < 0 || Curve.Keys.Last().Time > static_cast<float>(End) ||
	    Curve.PreInfinityExtrap != RCCE_Constant || Curve.PostInfinityExtrap != RCCE_Constant)
	{
		return false;
	}
	TArray<FRichCurveKey> Values;
	Values.Reserve(Sampling.Keys);
	int32 LastChange = 0;
	for (int32 Key = 0; Key < Sampling.Keys; ++Key)
	{
		const float Time = static_cast<float>(Sampling.Rate.AsSeconds(Key));
		const float Value = Curve.Eval(Time, 0.0f);
		if (!FMath::IsFinite(Value))
		{
			return false;
		}
		if (Key > 0)
		{
			if (Value == Values.Last().Value)
			{
				continue;
			}
			if (Key - LastChange > 1)
			{
				Values.Last().InterpMode = RCIM_Constant;
			}
		}
		Values.Emplace(Time, Value);
		LastChange = Key;
	}
	Curve.Keys = MoveTemp(Values);
	return true;
}

// The CompressedRichCurve decoder expects a contiguous directory followed by aligned key payloads.
// Preserve full float times and force alignment gaps to zero for deterministic resource identities.
bool CompressCurve(FArchive& Directory, FArchive& Keys, const FRichCurve& Curve, float SampleRate)
{
	FCompressedRichCurve Encoded;
	Curve.CompressCurve(Encoded, 0.0f, SampleRate);
	if (Encoded.KeyTimeCompressionFormat != RCKTCF_float32)
	{
		return false;
	}
	const int32 ModeBytes = Encoded.CompressionFormat == RCCF_Mixed      ? Curve.Keys.Num()
	                        : Encoded.CompressionFormat == RCCF_Weighted ? 2 * Curve.Keys.Num()
	                                                                     : 0;
	const int32 Padding = Align(ModeBytes, 4) - ModeBytes;
	if (Padding)
	{
		if (Encoded.CompressedKeys.Num() < ModeBytes + Padding)
		{
			return false;
		}
		FMemory::Memzero(Encoded.CompressedKeys.GetData() + ModeBytes, Padding);
	}
	int32 Offset = static_cast<int32>(Keys.Tell());
	Directory << Encoded.CompressionFormat << Encoded.KeyTimeCompressionFormat << Encoded.PreInfinityExtrap
	          << Encoded.PostInfinityExtrap;
	Directory.Serialize(&Encoded.ConstantValueNumKeys, sizeof(uint32));
	Directory << Offset;
	Keys.Serialize(Encoded.CompressedKeys.GetData(), Encoded.CompressedKeys.Num());
	return !Directory.IsError() && !Keys.IsError();
}

bool WriteCurveRecords(FArchive& Source, const AnimWire::FSequenceHeader& Header, const FTargetSampling& Sampling,
                       FArchive& Writer, FResourceArtifact& Artifact, TArray<uint8>& Stream)
{
	int32 Count = Header.Curves;
	Writer << Count;
	const int32 DirectorySize = Count * 12;
	Stream.SetNumZeroed(DirectorySize);
	FMemoryWriter Directory(Stream, true);
	FMemoryWriter Keys(Stream, true, true);
	const float SampleRate = static_cast<float>(Sampling.Rate.AsDecimal());
	TSet<FString> Seen;
	for (int32 Index = 0; Index < Count; ++Index)
	{
		FString Name;
		if (!ReadText(Source, Name) || Name.Len() >= NAME_SIZE)
		{
			return false;
		}
		int32 Number = 0;
		Source << Number;
		const FString Identity = Name.ToLower() + TEXT("\n") + FString::FromInt(Number);
		if (Number < 0 || (Number == 0 && Name == TEXT("None")) || Seen.Contains(Identity))
		{
			return false;
		}
		Seen.Add(Identity);
		FRichCurve Curve;
		if (!ReadCurve(Source, Curve) ||
		    (!Sampling.bDirect && Header.Additive && !ResampleAdditiveCurve(Curve, Sampling)) ||
		    !CompressCurve(Directory, Keys, Curve, SampleRate))
		{
			return false;
		}
		const int32 NameIndex = Artifact.Names.Add(MoveTemp(Name));
		Artifact.Relocations.Add(FRelocation{static_cast<int32>(Writer.Tell()), ERelocation::Name, NameIndex, Number});
		uint64 Placeholder = 0;
		Writer << Placeholder;
	}
	return Directory.Tell() == DirectorySize && !Writer.IsError();
}

bool WriteCodecPayload(FArchive& Writer, FUECompressedAnimDataMutable& Bones, FString& CurvePath, TArray<uint8>& Curves)
{
	TArray<uint8> Packed;
	const bool bHasBones = !Bones.CompressedTrackOffsets.IsEmpty();
	if (bHasBones)
	{
		Bones.BuildFinalBuffer(Packed);
	}
	int32 Size = Packed.Num();
	// Inline bytes work with every supported loader without manufacturing a platform memory mapping.
	bool bMapped = false;
	Writer << Size << bMapped;
	Writer.Serialize(Packed.GetData(), Packed.Num());
	FString BoneHandle = bHasBones ? AnimWire::BoneCodecName : TEXT("");
	Writer << BoneHandle << CurvePath << Curves;
	if (bHasBones)
	{
		// UE's public native serializer installs the decoder's offset counts and constant-key format tags.
		FUECompressedAnimData CodecData(Bones);
		static_cast<ICompressedAnimData&>(CodecData).SerializeCompressedData(nullptr, Writer);
	}
	return !Writer.IsError();
}
} // namespace

bool BuildAnimation(const FResourceSlot& Slot, const FModPlatformProfile& Profile, FResourceArtifact& Out,
                    FString& Error)
{
	if (Slot.Kind != TEXT("Animation") ||
	    (Slot.Version != AnimWire::Version && Slot.Version != AnimWire::RateVersion) || !Slot.Dependencies.IsEmpty() ||
	    Slot.Input.Num() > AnimWire::MaxBytes)
	{
		Error = TEXT("Unsupported animation resource protocol or size.");
		return false;
	}
	FMemoryReader Source(Slot.Input, true);
	AnimWire::FSequenceHeader Header;
	FTargetSampling Sampling;
	FString CurvePath;
	FUECompressedAnimDataMutable Bones;
	TArray<FTrackToSkeletonMap> Map;
	if (!Header.Serialize(Source, Slot.Version) || !ReadText(Source, CurvePath) ||
	    !CurvePath.StartsWith(TEXT("/Mod_"), ESearchCase::CaseSensitive) ||
	    !CurvePath.EndsWith(AnimWire::CurveCodecName, ESearchCase::CaseSensitive) ||
	    !Sampling.Select(Source, Header, Slot.Version, Profile.Platform))
	{
		Error = TEXT("Invalid animation timing, target, codec identity or sample ranges.");
		return false;
	}

	// Bound each decoder to its own range. Ordinary rich curves may be
	// shared by several rates and need not follow the selected track block.
	Source.SetLimitSize(Sampling.Stream.TrackEnd);
	Source.Seek(Sampling.Stream.TrackStart);
	if (!BuildTracks(Source, Header, Sampling, Bones, Map) || Source.Tell() != Sampling.Stream.TrackEnd)
	{
		Error = TEXT("Corrupt skeletal animation samples for ") + Profile.Platform;
		return false;
	}
	Source.SetLimitSize(Sampling.Stream.CurveEnd);
	Source.Seek(Sampling.Stream.CurveStart);

	FResourceArtifact Result;
	FMemoryWriter Writer(Result.Bytes, true);
	Writer.SetFilterEditorOnly(true);
	int32 RawSize = Slot.Input.Num();
	Writer << RawSize << Map;
	TArray<uint8> Curves;
	if (!WriteCurveRecords(Source, Header, Sampling, Writer, Result, Curves) || Source.IsError() ||
	    Source.Tell() != Sampling.Stream.CurveEnd || !WriteCodecPayload(Writer, Bones, CurvePath, Curves))
	{
		Error = TEXT("Corrupt animation curves or native animation data for ") + Profile.Platform;
		return false;
	}
	Out = MoveTemp(Result);
	return true;
}
} // namespace ModContent
