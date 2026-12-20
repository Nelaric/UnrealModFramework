// Copyright (c) 2026 Nelaric Contributors
/** @file ModAnimationCompiler.cpp
 * @brief Samples evaluated animation data before selecting a platform codec representation.
 */
#include "ModAnimationCompiler.h"

#include "Animation/ModAnimationFormat.h"
#include "Animation/AnimBoneCompressionSettings.h"
#include "Animation/AnimCompress_BitwiseCompressOnly.h"
#include "Animation/AnimCurveCompressionCodec_CompressedRichCurve.h"
#include "Animation/AnimCurveCompressionSettings.h"
#include "Animation/AnimData/IAnimationDataModel.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "Animation/VariableFrameStrippingSettings.h"
#include "Containers/StringConv.h"
#include "EngineUtils.h"
#include "Misc/ScopeExit.h"
#include "ModAnimationTiming.h"
#include "Serialization/MemoryWriter.h"
#include "UObject/PerPlatformProperties.h"
#include "UObject/UnrealType.h"

#include <numeric>

namespace Mod::Editor
{
namespace
{
namespace Wire = ModContent::AnimWire;

using Wire::BoneSettingsName;
using Wire::CurveSettingsName;

bool HasPortableCodecs(const UAnimSequence& Sequence)
{
	const auto* Bones = Sequence.BoneCompressionSettings.Get();
	const auto* Curves = Sequence.CurveCompressionSettings.Get();
	return Bones && Bones->GetOuter() == &Sequence && Bones->Codecs.Num() == 1 &&
	       Cast<UAnimCompress_BitwiseCompressOnly>(Bones->Codecs[0]) &&
	       Bones->Codecs[0]->GetCodecDDCHandle() == Wire::BoneCodecName && Curves && Curves->GetOuter() == &Sequence &&
	       Cast<UAnimCurveCompressionCodec_CompressedRichCurve>(Curves->Codec) &&
	       Curves->Codec->GetName() == Wire::CurveCodecName;
}

// Use the reflected type as well as the field name. A future engine can change the representation.
template <typename T> T* SequenceField(UAnimSequence& Sequence, const TCHAR* Name)
{
	const auto* Field = FindFProperty<FStructProperty>(Sequence.GetClass(), Name);
	return Field && Field->Struct == T::StaticStruct() ? Field->ContainerPtrToValuePtr<T>(&Sequence) : nullptr;
}

/// The editor's raw pose evaluator handles transform curves, virtual bones and additive base poses.
/// Calling these sampling APIs directly avoids selecting a cook platform, DDC key or compression preset.
class FAnimationSampler final : public FCompressibleAnimData
{
public:
	explicit FAnimationSampler(UAnimSequence& Sequence) : FCompressibleAnimData(&Sequence, false, nullptr)
	{
	}

	void Sample(UAnimSequence& Sequence, const FFrameRate& Rate, TArray<FBoneAnimationTrack>& Tracks)
	{
		// Bake motion before runtime root extraction. In particular an additive pose evaluation
		// must not replace the source root with a locked reference transform.
		const TGuardValue<bool> RestoreLock(Sequence.bForceRootLock, false);
		const TGuardValue<bool> RestoreMotion(Sequence.bEnableRootMotion, false);
		if (Sequence.CanBakeAdditive())
		{
			BakeOutAdditiveIntoRawData(Rate, Tracks, RawFloatCurves);
			AdditiveBaseAnimationData.Empty();
		}
		else
		{
			ResampleAnimationTrackData(Rate, Tracks);
		}
		Tracks.Sort([](const FBoneAnimationTrack& A, const FBoneAnimationTrack& B)
		            { return A.BoneTreeIndex < B.BoneTreeIndex; });
	}
};

// A shared grid can still fit an older sequence whose separate dense rate
// streams would exceed the archive budget. Compute it only on that path.
bool BuildSharedGrid(Wire::FSequenceHeader& Header)
{
	const FFrameRate Source = Header.Grid;
	const int32 Frames = Header.Keys - 1;
	int64 Multiple = 1;
	const int64 Limit = (Wire::MaxSamples - 1) / Frames;
	for (const FFrameRate& Rate : Header.Rates)
	{
		const int64 Top = static_cast<int64>(Rate.Numerator) * Source.Denominator;
		const int64 Bottom = static_cast<int64>(Rate.Denominator) * Source.Numerator;
		const int64 Required = Top / std::gcd(Top, Bottom);
		const int64 Factor = Required / std::gcd(Multiple, Required);
		if (Multiple > Limit / Factor)
		{
			return false;
		}
		Multiple *= Factor;
	}
	const int64 Numerator = Source.Numerator * Multiple;
	const int64 Divisor = std::gcd(Numerator, static_cast<int64>(Source.Denominator));
	const int64 Reduced = Numerator / Divisor;
	if (Reduced > MAX_int32)
	{
		return false;
	}
	Header.Grid = FFrameRate(static_cast<int32>(Reduced), static_cast<int32>(Source.Denominator / Divisor));
	Header.Keys = static_cast<int32>(Multiple * Frames + 1);
	return Header.ValidGrid();
}

// UE converts a frame by multiplying it by a cross product in int64.
// Guard that operation before asking UE to resolve either endpoint.
bool MapsEndpoint(int32 FromFrames, const FFrameRate& From, int32 ToFrames, const FFrameRate& To)
{
	if (From == To)
	{
		return FromFrames == ToFrames;
	}
	if (static_cast<int64>(To.Numerator) * From.Denominator > MAX_int64 / FromFrames)
	{
		return false;
	}
	const FFrameTime End = FFrameRate::TransformTime(FFrameTime(FromFrames), From, To);
	return End.GetFrame().Value == ToFrames && FMath::IsNearlyZero(End.GetSubFrame());
}

// Use a reduced sampling fraction without changing the tagged platform rates.
bool PrepareSampling(const IAnimationDataModel& Model, const Wire::FSequenceHeader& Header, int64 AdditiveCurves,
                     int32 Keys, FFrameRate& Rate)
{
	const FFrameRate Source = Model.GetFrameRate();
	const int32 Frames = Model.GetNumberOfFrames();
	if (Frames < 1 || Frames >= Wire::MaxSamples || Keys < 2 || Keys > Wire::MaxSamples || Source.Numerator <= 0 ||
	    Source.Denominator <= 0 || Rate.Numerator <= 0 || Rate.Denominator <= 0 ||
	    static_cast<int64>(Header.Bones) * Keys * 40 > Wire::MaxBytes || AdditiveCurves * Keys * 32 > Wire::MaxBytes)
	{
		return false;
	}
	const int32 Divisor = std::gcd(Rate.Numerator, Rate.Denominator);
	Rate = FFrameRate(Rate.Numerator / Divisor, Rate.Denominator / Divisor);
	return MapsEndpoint(Frames, Source, Keys - 1, Rate) && MapsEndpoint(Keys - 1, Rate, Frames, Source);
}

bool CaptureAdditive(const UAnimSequence& Sequence, const IAnimationDataModel& Model, Wire::FSequenceHeader& Header,
                     int64& Curves)
{
	const EAdditiveAnimationType Mode = Sequence.GetAdditiveAnimType();
	if (Mode == AAT_None)
	{
		return true;
	}
	if ((Mode != AAT_LocalSpaceBase && Mode != AAT_RotationOffsetMeshSpace) || !Sequence.CanBakeAdditive() ||
	    Sequence.RefPoseType == ABPT_None || Sequence.RefPoseType >= ABPT_MAX)
	{
		return false;
	}
	Header.Additive = static_cast<uint8>(Mode);
	Header.BasePose = static_cast<uint8>(Sequence.RefPoseType);
	if (Sequence.RefPoseType == ABPT_AnimFrame || Sequence.RefPoseType == ABPT_LocalAnimFrame)
	{
		Header.BaseFrame = Sequence.RefFrameIndex;
	}

	Curves = Model.GetNumberOfFloatCurves();
	if (Sequence.RefPoseType == ABPT_AnimFrame || Sequence.RefPoseType == ABPT_AnimScaled)
	{
		const UAnimSequence* Base = Sequence.RefPoseSeq.Get();
		if (!Base || Base == &Sequence || Base->HasAnyFlags(RF_NeedPostLoad | RF_NeedLoad) ||
		    Base->GetSkeleton() != Sequence.GetSkeleton() || !Base->GetDataModelInterface().GetInterface() ||
		    Base->GetNumberOfSampledKeys() < 2)
		{
			return false;
		}
		Curves += Base->GetDataModelInterface()->GetNumberOfFloatCurves();
	}
	return true;
}

bool PrepareHeader(UAnimSequence& Sequence, const IAnimationDataModel& Model, const FPerPlatformFrameRate& Rates,
                   Wire::FSequenceHeader& Header, int64& AdditiveCurves)
{
	const FReferenceSkeleton& Skeleton = Sequence.GetSkeleton()->GetReferenceSkeleton();
	Header.Bones = Skeleton.GetNum();
	Header.SkeletonGuid = Sequence.GetSkeleton()->GetGuid();
	if (Header.Bones < 1 || Header.Bones > Wire::MaxChannels || !Header.SkeletonGuid.IsValid() ||
	    Model.GetNumBoneTracks() > Header.Bones || Model.GetNumberOfFloatCurves() > Wire::MaxChannels ||
	    !CaptureAdditive(Sequence, Model, Header, AdditiveCurves))
	{
		return false;
	}
	// Read the same effective values that the property serializer will emit.
	Header.Grid = Model.GetFrameRate();
	Header.Keys = Model.GetNumberOfKeys();
	for (int32 I = 0; I < Wire::TargetCount; ++I)
	{
		Header.Rates[I] = Rates.GetValueForPlatform(FName(ModContent::PerPlatform::Targets[I].IniName));
	}
	// The engine raw sampler intentionally skips missing bones. Reject that lossy case before sampling.
	TArray<FName> Names;
	Model.GetBoneTrackNames(Names);
	for (FName Name : Names)
	{
		if (Skeleton.FindBoneIndex(Name) == INDEX_NONE)
		{
			return false;
		}
	}
	Header.RootLock = static_cast<uint8>(Sequence.RootMotionRootLock);
	Header.Flags = (Sequence.bEnableRootMotion ? Wire::EnableRootMotion : 0) |
	               (Sequence.bForceRootLock ? Wire::ForceRootLock : 0) |
	               (Sequence.bUseNormalizedRootMotionScale ? Wire::NormalizedRootScale : 0) |
	               (Sequence.Interpolation == EAnimInterpolationType::Step ? Wire::StepInterpolation : 0);
	return Sequence.Interpolation == EAnimInterpolationType::Linear ||
	       Sequence.Interpolation == EAnimInterpolationType::Step;
}

// Every write is preceded by its exact byte budget. Only a size failure
// marks this memory archive as full, so bad input never retries a different codec.
bool FitsAnimationSlot(FArchive& Writer, int64 Bytes)
{
	if (Writer.IsError() || Bytes > Wire::MaxBytes - Writer.Tell())
	{
		Writer.SetError();
		return false;
	}
	return true;
}

bool WriteText(FArchive& Writer, const FString& Text)
{
	const FTCHARToUTF8 Utf8(*Text);
	int32 Length = Utf8.Length();
	if (Length <= 0 || Length > 4096 || !FitsAnimationSlot(Writer, 4 + Length))
	{
		return false;
	}
	Writer << Length;
	Writer.Serialize(const_cast<ANSICHAR*>(Utf8.Get()), Length);
	return !Writer.IsError();
}

// UE's component-wise equality includes quaternion W. Rotations with
// opposite signs remain distinct samples even when their poses match.
template <typename Array> bool IsVarying(const Array& Values)
{
	return Values.ContainsByPredicate([&Values](const auto& Value) { return Value != Values[0]; });
}

bool WriteTrack(FArchive& Writer, FBoneAnimationTrack& Track, int32 Keys, bool bCompact)
{
	FRawAnimSequenceTrack& Samples = Track.InternalTrackData;
	if (Samples.PosKeys.Num() != Keys || Samples.RotKeys.Num() != Keys || Samples.ScaleKeys.Num() != Keys)
	{
		return false;
	}
	uint8 Mask = Wire::DenseChannels;
	if (bCompact)
	{
		Mask = (IsVarying(Samples.PosKeys) ? Wire::DenseTranslation : 0) |
		       (IsVarying(Samples.RotKeys) ? Wire::DenseRotation : 0) |
		       (IsVarying(Samples.ScaleKeys) ? Wire::DenseScale : 0);
	}
	const int32 Positions = (Mask & Wire::DenseTranslation) ? Keys : 1;
	const int32 Rotations = (Mask & Wire::DenseRotation) ? Keys : 1;
	const int32 Scales = (Mask & Wire::DenseScale) ? Keys : 1;
	if (!FitsAnimationSlot(Writer, (bCompact ? 5 : 4) + 12LL * (Positions + Scales) + 16LL * Rotations))
	{
		return false;
	}
	Writer << Track.BoneTreeIndex;
	if (bCompact)
	{
		Writer << Mask;
	}
	for (int32 Key = 0; Key < Positions; ++Key)
	{
		FVector3f& Position = Samples.PosKeys[Key];
		if (Position.ContainsNaN())
		{
			return false;
		}
		Writer << Position.X << Position.Y << Position.Z;
	}
	for (int32 Key = 0; Key < Rotations; ++Key)
	{
		FQuat4f& Rotation = Samples.RotKeys[Key];
		if (Rotation.ContainsNaN() || !Rotation.IsNormalized())
		{
			return false;
		}
		Writer << Rotation.X << Rotation.Y << Rotation.Z << Rotation.W;
	}
	for (int32 Key = 0; Key < Scales; ++Key)
	{
		FVector3f& Scale = Samples.ScaleKeys[Key];
		if (Scale.ContainsNaN())
		{
			return false;
		}
		Writer << Scale.X << Scale.Y << Scale.Z;
	}
	return !Writer.IsError();
}

bool WriteCurve(FArchive& Writer, const FFloatCurve& Source)
{
	const FRichCurve& Curve = Source.FloatCurve;
	int32 Count = Curve.Keys.Num();
	const FName Name = Source.GetName();
	if (Name.IsNone() || Count > Wire::MaxSamples || !FMath::IsFinite(Curve.DefaultValue) ||
	    Curve.PreInfinityExtrap > RCCE_None || Curve.PostInfinityExtrap > RCCE_None ||
	    !WriteText(Writer, Name.GetPlainNameString()) || !FitsAnimationSlot(Writer, 14 + Count * 26LL))
	{
		return false;
	}
	int32 Number = Name.GetNumber();
	float Default = Curve.DefaultValue;
	uint8 Pre = Curve.PreInfinityExtrap;
	uint8 Post = Curve.PostInfinityExtrap;
	Writer << Number << Default << Pre << Post << Count;
	float Previous = 0;
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const FRichCurveKey& Key = Curve.Keys[Index];
		Wire::FCurveSample Sample{Key.Time,
		                          Key.Value,
		                          Key.ArriveTangent,
		                          Key.LeaveTangent,
		                          Key.ArriveTangentWeight,
		                          Key.LeaveTangentWeight,
		                          static_cast<uint8>(Key.InterpMode),
		                          static_cast<uint8>(Key.TangentWeightMode)};
		if ((Index > 0 && Key.Time <= Previous) || Key.InterpMode > RCIM_Cubic ||
		    Key.TangentWeightMode > RCTWM_WeightedBoth || !Sample.Serialize(Writer))
		{
			return false;
		}
		Previous = Key.Time;
	}
	return !Writer.IsError();
}

enum class EAnimationCapture
{
	Complete,
	RetrySharedGrid,
	Invalid
};

EAnimationCapture WriteCurves(FArchive& Writer, TArray<FFloatCurve>& Curves, TArray<FName>& Names, bool bFirst)
{
	Curves.Sort([](const FFloatCurve& A, const FFloatCurve& B) { return A.GetName().LexicalLess(B.GetName()); });
	FName LastName = NAME_None;
	for (int32 Index = 0; Index < Curves.Num(); ++Index)
	{
		const FName Name = Curves[Index].GetName();
		if (Name == LastName)
		{
			return EAnimationCapture::Invalid;
		}
		if (bFirst)
		{
			Names.Add(Name);
		}
		else if (Name != Names[Index])
		{
			return EAnimationCapture::RetrySharedGrid;
		}
		if (!WriteCurve(Writer, Curves[Index]))
		{
			return Writer.IsError() ? EAnimationCapture::RetrySharedGrid : EAnimationCapture::Invalid;
		}
		LastName = Name;
	}
	return EAnimationCapture::Complete;
}

EAnimationCapture WriteTracks(FArchive& Writer, TArray<FBoneAnimationTrack>& Tracks, TArray<int32>& BoneIndices,
                              int32 Bones, int32 Keys, bool bCompact, bool bFirst)
{
	int32 Previous = INDEX_NONE;
	for (int32 Track = 0; Track < Tracks.Num(); ++Track)
	{
		const int32 Bone = Tracks[Track].BoneTreeIndex;
		if (Bone <= Previous || Bone >= Bones)
		{
			return EAnimationCapture::Invalid;
		}
		if (bFirst)
		{
			BoneIndices.Add(Bone);
		}
		else if (Bone != BoneIndices[Track])
		{
			return EAnimationCapture::RetrySharedGrid;
		}
		if (!WriteTrack(Writer, Tracks[Track], Keys, bCompact))
		{
			return Writer.IsError() ? EAnimationCapture::RetrySharedGrid : EAnimationCapture::Invalid;
		}
		Previous = Bone;
	}
	return EAnimationCapture::Complete;
}

EAnimationCapture WriteAnimation(UAnimSequence& Sequence, const IAnimationDataModel& Model,
                                 Wire::FSequenceHeader Header, int64 AdditiveCurves, ModContent::FResourceSlot& Slot,
                                 FString& Error)
{
	const bool bCompact = Slot.Version == Wire::RateVersion;
	FMemoryWriter Writer(Slot.Input, true);
	TArray<int32> BoneIndices;
	TArray<FName> CurveNames;
	for (int32 I = 0; I < (bCompact ? Wire::TargetCount : 1); ++I)
	{
		if (bCompact && Header.RateOwner(I) != I)
		{
			continue;
		}
		FFrameRate Rate = bCompact ? Header.Rates[I] : Header.Grid;
		const int32 Keys = bCompact ? Header.KeysForTarget(I) : Header.Keys;
		if (!PrepareSampling(Model, Header, AdditiveCurves, Keys, Rate))
		{
			const TCHAR* Target = bCompact ? ModContent::PerPlatform::Targets[I].Platform : TEXT("the shared grid");
			Error = FString::Printf(TEXT("Animation exceeds the sampling budget or UE time conversion range for %s ")
			                            TEXT("at %d/%d fps (%d keys): %s"),
			                        Target, Rate.Numerator, Rate.Denominator, Keys, *Sequence.GetPathName());
			return EAnimationCapture::Invalid;
		}

		// Release all raw pose data before allocating the next rate.
		FAnimationSampler Sampler(Sequence);
		TArray<FBoneAnimationTrack> Tracks;
		Sampler.Sample(Sequence, Rate, Tracks);
		const int32 CurveCount = Header.Additive ? Sampler.RawFloatCurves.Num() : Model.GetNumberOfFloatCurves();
		if (I == 0)
		{
			Header.Tracks = Tracks.Num();
			Header.Curves = CurveCount;
			if (!Tracks.IsEmpty() && Tracks[0].BoneTreeIndex == 0)
			{
				Header.Flags |= Wire::RootTrack;
			}
			if (!Header.Serialize(Writer, Slot.Version) ||
			    !WriteText(Writer, Sequence.CurveCompressionSettings->Codec->GetPathName()))
			{
				return EAnimationCapture::Invalid;
			}
		}
		else if (Tracks.Num() != Header.Tracks || CurveCount != Header.Curves)
		{
			return EAnimationCapture::RetrySharedGrid;
		}

		int32 Length = 0;
		const int64 Block = Writer.Tell();
		if (bCompact)
		{
			if (!FitsAnimationSlot(Writer, sizeof(Length)))
			{
				return EAnimationCapture::RetrySharedGrid;
			}
			Writer << Length;
		}
		EAnimationCapture Result = WriteTracks(Writer, Tracks, BoneIndices, Header.Bones, Keys, bCompact, I == 0);
		if (Result == EAnimationCapture::Complete && Header.Additive)
		{
			Result = WriteCurves(Writer, Sampler.RawFloatCurves, CurveNames, I == 0);
		}
		if (Result != EAnimationCapture::Complete)
		{
			return Result;
		}
		if (bCompact)
		{
			const int64 End = Writer.Tell();
			Length = static_cast<int32>(End - Block - sizeof(Length));
			Writer.Seek(Block);
			Writer << Length;
			Writer.Seek(End);
		}
	}
	// Absolute curves have their own time domain and are shared by all rates.
	if (!Header.Additive)
	{
		TArray<FFloatCurve> Curves = Model.GetFloatCurves();
		return Curves.Num() == Header.Curves ? WriteCurves(Writer, Curves, CurveNames, true)
		                                     : EAnimationCapture::Invalid;
	}
	return Writer.IsError() ? EAnimationCapture::Invalid : EAnimationCapture::Complete;
}
} // namespace

FAnimationCodecScope::FAnimationCodecScope(UObject& Object)
{
	if (Object.GetClass() != UAnimSequence::StaticClass() || Object.IsTemplate())
	{
		return;
	}
	UAnimSequence& Asset = static_cast<UAnimSequence&>(Object);
	// Editor-side asynchronous sampling may still be reading the settings. Do not borrow its compressed result.
	Asset.WaitOnExistingCompression();
	if (FindObject<UObject>(&Asset, BoneSettingsName) || FindObject<UObject>(&Asset, CurveSettingsName))
	{
		return;
	}
	auto* RuntimeBones = NewObject<UAnimBoneCompressionSettings>(&Asset, BoneSettingsName);
	RuntimeBones->Codecs.Add(NewObject<UAnimCompress_BitwiseCompressOnly>(RuntimeBones, Wire::BoneCodecName));
	auto* RuntimeCurves = NewObject<UAnimCurveCompressionSettings>(&Asset, CurveSettingsName);
	RuntimeCurves->Codec =
	    NewObject<UAnimCurveCompressionCodec_CompressedRichCurve>(RuntimeCurves, Wire::CurveCodecName);

	Sequence = &Asset;
	Bones = Asset.BoneCompressionSettings.Get();
	Curves = Asset.CurveCompressionSettings.Get();
	Stripping = Asset.VariableFrameStrippingSettings.Get();
	Asset.BoneCompressionSettings = RuntimeBones;
	Asset.CurveCompressionSettings = RuntimeCurves;
	Asset.VariableFrameStrippingSettings = nullptr;
}

bool FAnimationCodecScope::PrepareTiming(FString& Error)
{
	if (!Sequence || ActiveRates)
	{
		return true;
	}
	const IAnimationDataModel* Model = Sequence->GetDataModelInterface().GetInterface();
	FPerPlatformFrameRate* Rates = SequenceField<FPerPlatformFrameRate>(*Sequence, TEXT("PlatformTargetFrameRate"));
	if (!Model || !Rates || Model->GetNumberOfKeys() != static_cast<int64>(Model->GetNumberOfFrames()) + 1)
	{
		Error =
		    TEXT("Missing or invalid animation data model or platform frame rate property: ") + Sequence->GetPathName();
		return false;
	}
	FPerPlatformFrameRate Resolved;
	if (!ResolveAnimationRates(Model->GetFrameRate(), Model->GetNumberOfFrames(), *Rates, Resolved, Error))
	{
		Error += Sequence->GetPathName();
		return false;
	}
	if (Rates->Default != Resolved.Default || !Rates->PerPlatform.OrderIndependentCompareEqual(Resolved.PerPlatform))
	{
		// FinalizeProperties gathers the original field addresses after serialization.
		// The owning export scope must keep the same values until that pass finishes.
		OriginalRates = MakeUnique<FPerPlatformFrameRate>(MoveTemp(*Rates));
		ActiveRates = Rates;
		*Rates = MoveTemp(Resolved);
	}
	return true;
}

FAnimationCodecScope::~FAnimationCodecScope()
{
	if (ActiveRates)
	{
		*ActiveRates = MoveTemp(*OriginalRates);
	}
	if (Sequence)
	{
		Sequence->BoneCompressionSettings = Bones;
		Sequence->CurveCompressionSettings = Curves;
		Sequence->VariableFrameStrippingSettings = Stripping;
	}
}

bool CompileAnimation(UObject& Object, FArchive& Properties,
                      TFunctionRef<bool(ModContent::FResourceSlot&&)> AddResource, FString& Error)
{
	auto& Sequence = static_cast<UAnimSequence&>(Object);
	const IAnimationDataModel* Model = Sequence.GetDataModelInterface().GetInterface();
	FRawCurveTracks* Raw = SequenceField<FRawCurveTracks>(Sequence, TEXT("RawCurveData"));
	const FPerPlatformFrameRate* Rates =
	    SequenceField<FPerPlatformFrameRate>(Sequence, TEXT("PlatformTargetFrameRate"));
	Wire::FSequenceHeader Header;
	int64 AdditiveCurves = 0;
	if (!Sequence.GetSkeleton() || !Model || !Raw || !Rates || !HasPortableCodecs(Sequence) ||
	    !PrepareHeader(Sequence, *Model, *Rates, Header, AdditiveCurves))
	{
		Error =
		    TEXT("Animation requires a valid skeleton, additive base and target frame rates: ") + Object.GetPathName();
		return false;
	}

	ModContent::FResourceSlot Slot;
	Slot.Kind = TEXT("Animation");
	Slot.Version = Wire::RateVersion;
	EAnimationCapture Result = WriteAnimation(Sequence, *Model, Header, AdditiveCurves, Slot, Error);
	if (Result == EAnimationCapture::RetrySharedGrid && BuildSharedGrid(Header))
	{
		Slot.Input.Reset();
		Slot.Version = Wire::Version;
		Result = WriteAnimation(Sequence, *Model, Header, AdditiveCurves, Slot, Error);
	}
	if (Result != EAnimationCapture::Complete)
	{
		if (Error.IsEmpty())
		{
			Error = TEXT("Invalid or oversized animation tracks or curves in ") + Object.GetPathName();
		}
		return false;
	}

	// Base serialization retains notifies, sync markers, skeleton ID, baked attributes and root motion settings.
	// Keep raw curves out of tagged properties. The runtime codec consumes them from the slot.
	FRawCurveTracks EditorCurves;
	Swap(EditorCurves, *Raw);
	ON_SCOPE_EXIT
	{
		Swap(EditorCurves, *Raw);
	};
	Sequence.UAnimSequenceBase::Serialize(Properties);
	const FStripDataFlags Stripped(Properties);
	bool bCompressed = true;
	Properties << bCompressed;
	if (Properties.IsError() || !Stripped.IsEditorDataStripped() || !AddResource(MoveTemp(Slot)))
	{
		if (Error.IsEmpty())
		{
			Error = TEXT("Failed to serialize animation properties in ") + Object.GetPathName();
		}
		return false;
	}
	return true;
}
} // namespace Mod::Editor
