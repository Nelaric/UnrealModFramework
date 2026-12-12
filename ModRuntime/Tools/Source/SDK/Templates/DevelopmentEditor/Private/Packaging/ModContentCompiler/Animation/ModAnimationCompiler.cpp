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

	void Sample(UAnimSequence& Sequence, const IAnimationDataModel& Model, const FFrameRate& Rate,
	            TArray<FBoneAnimationTrack>& Tracks)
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
			RawFloatCurves = Model.GetFloatCurves();
		}
		Tracks.Sort([](const FBoneAnimationTrack& A, const FBoneAnimationTrack& B)
		            { return A.BoneTreeIndex < B.BoneTreeIndex; });
		RawFloatCurves.Sort([](const FFloatCurve& A, const FFloatCurve& B)
		                    { return A.GetName().LexicalLess(B.GetName()); });
	}
};

// A common rational rate retains each original and requested sample exactly. For instance,
// 24 and 30 fps need a 120 fps grid. Never round the end of a clip to a different duration.
bool BuildTiming(const IAnimationDataModel& Model, const FPerPlatformFrameRate& Rates, Wire::FSequenceHeader& Header)
{
	const FFrameRate Source = Model.GetFrameRate();
	const int32 Frames = Model.GetNumberOfFrames();
	if (Source.Numerator <= 0 || Source.Denominator <= 0 || Frames < 1 || Frames >= Wire::MaxSamples ||
	    Model.GetNumberOfKeys() != Frames + 1 || Rates.Default.Numerator <= 0 || Rates.Default.Denominator <= 0)
	{
		return false;
	}

	int64 Multiple = 1;
	const int64 Limit = (Wire::MaxSamples - 1) / Frames;
	for (int32 I = 0; I < Wire::TargetCount; ++I)
	{
		const auto& Target = ModContent::PerPlatform::Targets[I];
		const FFrameRate Rate = Rates.GetValueForPlatform(FName(Target.IniName));
		if (Rate.Numerator <= 0 || Rate.Denominator <= 0)
		{
			return false;
		}
		Header.Rates[I] = Rate;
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
	// FFrameRate::TransformTime internally multiplies the source frame by a cross product.
	if (Reduced > MAX_int32 || Reduced * Source.Denominator > MAX_int64 / Frames)
	{
		return false;
	}
	Header.Grid = FFrameRate(static_cast<int32>(Reduced), static_cast<int32>(Source.Denominator / Divisor));
	Header.Keys = static_cast<int32>(Multiple * Frames + 1);
	return Header.ValidGrid();
}

bool CaptureAdditive(const UAnimSequence& Sequence, const IAnimationDataModel& Model, Wire::FSequenceHeader& Header)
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

	int64 Curves = Model.GetNumberOfFloatCurves();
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
	return Curves * Header.Keys * 32 <= Wire::MaxBytes;
}

bool PrepareHeader(UAnimSequence& Sequence, const IAnimationDataModel& Model, const FPerPlatformFrameRate& Rates,
                   Wire::FSequenceHeader& Header)
{
	const FReferenceSkeleton& Skeleton = Sequence.GetSkeleton()->GetReferenceSkeleton();
	Header.Bones = Skeleton.GetNum();
	Header.SkeletonGuid = Sequence.GetSkeleton()->GetGuid();
	if (Header.Bones < 1 || Header.Bones > Wire::MaxChannels || !Header.SkeletonGuid.IsValid() ||
	    Model.GetNumBoneTracks() > Header.Bones || Model.GetNumberOfFloatCurves() > Wire::MaxChannels ||
	    !BuildTiming(Model, Rates, Header) || static_cast<int64>(Header.Bones) * Header.Keys * 40 > Wire::MaxBytes ||
	    !CaptureAdditive(Sequence, Model, Header))
	{
		return false;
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

bool WriteText(FArchive& Writer, const FString& Text)
{
	const FTCHARToUTF8 Utf8(*Text);
	int32 Length = Utf8.Length();
	if (Length <= 0 || Length > 4096 || Writer.Tell() + 4 + Length > Wire::MaxBytes)
	{
		return false;
	}
	Writer << Length;
	Writer.Serialize(const_cast<ANSICHAR*>(Utf8.Get()), Length);
	return !Writer.IsError();
}

bool WriteTrack(FArchive& Writer, const Wire::FSequenceHeader& Header, FBoneAnimationTrack& Track)
{
	FRawAnimSequenceTrack& Samples = Track.InternalTrackData;
	if (Track.BoneTreeIndex < 0 || Track.BoneTreeIndex >= Header.Bones || Samples.PosKeys.Num() != Header.Keys ||
	    Samples.RotKeys.Num() != Header.Keys || Samples.ScaleKeys.Num() != Header.Keys)
	{
		return false;
	}
	Writer << Track.BoneTreeIndex;
	for (FVector3f& Position : Samples.PosKeys)
	{
		if (Position.ContainsNaN())
		{
			return false;
		}
		Writer << Position.X << Position.Y << Position.Z;
	}
	for (FQuat4f& Rotation : Samples.RotKeys)
	{
		if (Rotation.ContainsNaN() || !Rotation.IsNormalized())
		{
			return false;
		}
		Writer << Rotation.X << Rotation.Y << Rotation.Z << Rotation.W;
	}
	for (FVector3f& Scale : Samples.ScaleKeys)
	{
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
	    !WriteText(Writer, Name.GetPlainNameString()) || Writer.Tell() + 14 + Count * 26LL > Wire::MaxBytes)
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

bool WriteAnimation(UAnimSequence& Sequence, const IAnimationDataModel& Model, Wire::FSequenceHeader& Header,
                    TArray<uint8>& Bytes)
{
	FAnimationSampler Sampler(Sequence);
	TArray<FBoneAnimationTrack> Tracks;
	Sampler.Sample(Sequence, Model, Header.Grid, Tracks);
	Header.Tracks = Tracks.Num();
	Header.Curves = Sampler.RawFloatCurves.Num();
	if (Tracks.Num() && Tracks[0].BoneTreeIndex == 0)
	{
		Header.Flags |= Wire::RootTrack;
	}
	FMemoryWriter Writer(Bytes, true);
	if (!Header.Serialize(Writer) || !WriteText(Writer, Sequence.CurveCompressionSettings->Codec->GetPathName()) ||
	    Writer.Tell() + Header.TrackBytes() > Wire::MaxBytes)
	{
		return false;
	}
	int32 Previous = INDEX_NONE;
	for (FBoneAnimationTrack& Track : Tracks)
	{
		if (Track.BoneTreeIndex <= Previous || !WriteTrack(Writer, Header, Track))
		{
			return false;
		}
		Previous = Track.BoneTreeIndex;
	}
	FName LastName = NAME_None;
	for (const FFloatCurve& Curve : Sampler.RawFloatCurves)
	{
		if (LastName == Curve.GetName() || !WriteCurve(Writer, Curve))
		{
			return false;
		}
		LastName = Curve.GetName();
	}
	return !Writer.IsError();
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

FAnimationCodecScope::~FAnimationCodecScope()
{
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
	if (!Sequence.GetSkeleton() || !Model || !Raw || !Rates || !HasPortableCodecs(Sequence) ||
	    !PrepareHeader(Sequence, *Model, *Rates, Header))
	{
		Error = TEXT("Animation requires a valid skeleton, additive base and representable target frame grid: ") +
		        Object.GetPathName();
		return false;
	}

	ModContent::FResourceSlot Slot;
	Slot.Kind = TEXT("Animation");
	Slot.Version = Wire::Version;
	if (!WriteAnimation(Sequence, *Model, Header, Slot.Input))
	{
		Error = TEXT("Invalid or oversized animation tracks or curves in ") + Object.GetPathName();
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
