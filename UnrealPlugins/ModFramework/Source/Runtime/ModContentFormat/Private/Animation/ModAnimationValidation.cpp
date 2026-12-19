// Copyright (c) 2026 Nelaric Contributors
/** @file ModAnimationValidation.cpp
 * @brief Enforces the native sequence decoder's settings classes, ownership
 * and preload requirements.
 */
#include "ModAnimationValidation.h"

#include "Animation/ModAnimationStreams.h"
#include "Containers/StringConv.h"
#include "Serialization/MemoryReader.h"
#include "UObject/ObjectMacros.h"

namespace ModContent::AnimWire
{
namespace
{
bool HasEngineClass(const FPortablePackage& Package, const FPortableExport& Object, const TCHAR* Name)
{
	if (Object.Class >= 0)
	{
		return false;
	}
	const auto& Class = Package.Imports[-Object.Class - 1];
	return Class.ObjectName.Equals(Name, ESearchCase::CaseSensitive) && Class.Outer < 0 &&
	       Package.Imports[-Class.Outer - 1].ObjectName.Equals(TEXT("/Script/Engine"), ESearchCase::CaseSensitive);
}

const FPropertySpan* FindMember(TConstArrayView<FPropertySpan> Spans, const TCHAR* Name)
{
	return Spans.FindByPredicate(
	    [Name](const FPropertySpan& Span) {
		    return Span.Name.Equals(Name, ESearchCase::IgnoreCase) && !Span.Number && !Span.ArrayIndex &&
		           !Span.bSkipped;
	    });
}

// UAnimSequence calls GetCodec while serializing. A valid reference alone does not ensure
// that the settings (or their codec objects) are out of RF_NeedLoad by this point.
const FPortableExport* PreloadedChild(const FPortablePackage& Package, const FPortableExport& Owner,
                                      const FPropertySpan* Property, const TCHAR* ExpectedClass, bool bArray)
{
	if (!Property || Property->Relocations.Num() != 1 || Property->Size != (bArray ? 8 : 4) ||
	    Property->Type != (bArray ? TEXT("ArrayProperty") : TEXT("ObjectProperty")))
	{
		return nullptr;
	}
	if (bArray && FPlatformMemory::ReadUnaligned<int32>(Owner.Data.GetData() + Property->Offset) != 1)
	{
		return nullptr;
	}
	const FRelocation& Target = Property->Relocations[0];
	if (Target.Kind != ERelocation::Object || Target.Offset != Property->Offset + Property->Size - 4 ||
	    Target.Index <= 0 || !Owner.Dependencies[0].Contains(Target.Index))
	{
		return nullptr;
	}
	const FPortableExport& Child = Package.Exports[Target.Index - 1];
	if (Child.Outer <= 0 || &Package.Exports[Child.Outer - 1] != &Owner ||
	    (Child.ObjectFlags & (RF_Public | RF_ClassDefaultObject | RF_ArchetypeObject)) ||
	    !HasEngineClass(Package, Child, ExpectedClass))
	{
		return nullptr;
	}
	return &Child;
}

bool CheckCodec(const FPortablePackage& Package, const FPortableExport& Export, TConstArrayView<FPropertySpan> Spans,
                bool bBones, FString& Error)
{
	const auto* Settings = PreloadedChild(
	    Package, Export, FindMember(Spans, bBones ? TEXT("BoneCompressionSettings") : TEXT("CurveCompressionSettings")),
	    bBones ? TEXT("AnimBoneCompressionSettings") : TEXT("AnimCurveCompressionSettings"), false);
	TArray<FPropertySpan> Members;
	if (!Settings ||
	    !Settings->ObjectName.Equals(bBones ? BoneSettingsName : CurveSettingsName, ESearchCase::CaseSensitive) ||
	    !InspectProperties(Package, *Settings, Members, Error))
	{
		return false;
	}
	const auto* Codec = PreloadedChild(Package, *Settings, FindMember(Members, bBones ? TEXT("Codecs") : TEXT("Codec")),
	                                   bBones ? TEXT("AnimCompress_BitwiseCompressOnly")
	                                          : TEXT("AnimCurveCompressionCodec_CompressedRichCurve"),
	                                   bBones);
	return Codec && Codec->ObjectName.Equals(bBones ? BoneCodecName : CurveCodecName, ESearchCase::CaseSensitive);
}

bool CheckObjectReference(const FPortablePackage& Package, const FPortableExport& Owner, const FPropertySpan* Span,
                          const TCHAR* ClassName)
{
	if (!Span || Span->Type != TEXT("ObjectProperty") || Span->Size != 4 || Span->Relocations.Num() != 1 ||
	    Span->Relocations[0].Kind != ERelocation::Object || Span->Relocations[0].Offset != Span->Offset)
	{
		return false;
	}
	const int32 Ref = Span->Relocations[0].Index;
	if (Ref > 0)
	{
		const FPortableExport& Target = Package.Exports[Ref - 1];
		return &Target != &Owner && !(Target.ObjectFlags & RF_ClassDefaultObject) &&
		       HasEngineClass(Package, Target, ClassName);
	}
	if (!Ref)
	{
		return false;
	}
	const FPortableImport& Target = Package.Imports[-Ref - 1];
	return Target.ClassPackage == TEXT("/Script/Engine") && Target.ClassName == ClassName;
}

bool CheckRates(const FPortablePackage& Package, const FPortableExport& Export, const FPropertySpan* Span,
                const FSequenceHeader& Header)
{
	// Absence of a delta means the native FPerPlatformFrameRate default, 30/1.
	const uint8* Values = nullptr;
	int32 Step = 0;
	if (Span)
	{
		if (Span->Type != TEXT("StructProperty"))
		{
			return false;
		}
		if (Span->Size == 12 && Span->Relocations.IsEmpty())
		{
			const uint8* Scalar = Export.Data.GetData() + Span->Offset;
			if (FPlatformMemory::ReadUnaligned<int32>(Scalar) != 1)
			{
				return false;
			}
			Values = Scalar + 4;
		}
		else if (Span->Size == 1 && Span->Relocations.Num() == 1 &&
		         Span->Relocations[0].Kind == ERelocation::Resource && Span->Relocations[0].Offset == Span->Offset)
		{
			const auto& FrameRate = Package.Resources[Span->Relocations[0].Index];
			if (PerPlatform::NativeSize(FrameRate) != 12)
			{
				return false;
			}
			Values = FrameRate.Input.GetData() + 1;
			Step = 8;
		}
		else
		{
			return false;
		}
	}
	for (int32 I = 0; I < TargetCount; ++I)
	{
		const int32 Rate = Values ? FPlatformMemory::ReadUnaligned<int32>(Values + I * Step) : 30;
		const int32 TimeBase = Values ? FPlatformMemory::ReadUnaligned<int32>(Values + I * Step + 4) : 1;
		if (Header.Rates[I].Numerator != Rate || Header.Rates[I].Denominator != TimeBase)
		{
			return false;
		}
	}
	return true;
}

bool CheckEnum(const FPortablePackage& Package, const FPropertySpan* Span, const TCHAR* Prefix, const TCHAR* Name,
               bool bDefault)
{
	if (!Span)
	{
		return bDefault;
	}
	if ((Span->Type != TEXT("EnumProperty") && Span->Type != TEXT("ByteProperty")) || Span->Size != 8 ||
	    Span->Relocations.Num() != 1 || Span->Relocations[0].Kind != ERelocation::Name || Span->Relocations[0].Number)
	{
		return false;
	}
	const FString& Value = Package.Names[Span->Relocations[0].Index];
	return Value == Name || Value == FString(Prefix) + Name;
}

bool CheckFlag(const FPropertySpan* Span, bool Expected, bool Default)
{
	return Span ? Span->Type == TEXT("BoolProperty") && Span->bBoolValue == Expected : Expected == Default;
}

bool CheckPlayback(const FPortablePackage& Package, const FPortableExport& Export, TConstArrayView<FPropertySpan> Spans,
                   const FSequenceHeader& Header)
{
	const auto* Length = FindMember(Spans, TEXT("SequenceLength"));
	if (!Length || Length->Type != TEXT("FloatProperty") || Length->Size != 4 || !Length->Relocations.IsEmpty())
	{
		return false;
	}
	const float Seconds = FPlatformMemory::ReadUnaligned<float>(Export.Data.GetData() + Length->Offset);
	const double Duration = static_cast<double>(Header.Keys - 1) * Header.Grid.Denominator / Header.Grid.Numerator;
	if (!FMath::IsFinite(Seconds) || Seconds <= 0 ||
	    !FMath::IsNearlyEqual(static_cast<double>(Seconds), Duration, FMath::Max(1.e-6, Duration * 1.e-6)))
	{
		return false;
	}
	for (int32 Target = 0; Target < TargetCount; ++Target)
	{
		// The duration represents the same interval on a common or a source
		// grid. UE derives its decompression clock from SequenceLength.
		const int32 TargetFrames = Header.KeysForTarget(Target) - 1;
		if (TargetFrames < 1 ||
		    FMath::RoundToDouble(static_cast<double>(Seconds) * Header.Rates[Target].AsDecimal()) != TargetFrames)
		{
			return false;
		}
	}
	constexpr const TCHAR* RootLocks[] = {TEXT("RefPose"), TEXT("AnimFirstFrame"), TEXT("Zero")};
	const bool bStep = (Header.Flags & StepInterpolation) != 0;
	return CheckRates(Package, Export, FindMember(Spans, TEXT("PlatformTargetFrameRate")), Header) &&
	       CheckObjectReference(Package, Export, FindMember(Spans, TEXT("Skeleton")), TEXT("Skeleton")) &&
	       CheckFlag(FindMember(Spans, TEXT("bEnableRootMotion")), (Header.Flags & EnableRootMotion) != 0, false) &&
	       CheckFlag(FindMember(Spans, TEXT("bForceRootLock")), (Header.Flags & ForceRootLock) != 0, false) &&
	       CheckFlag(FindMember(Spans, TEXT("bUseNormalizedRootMotionScale")),
	                 (Header.Flags & NormalizedRootScale) != 0, true) &&
	       CheckEnum(Package, FindMember(Spans, TEXT("RootMotionRootLock")), TEXT("ERootMotionRootLock::"),
	                 RootLocks[Header.RootLock], Header.RootLock == 0) &&
	       CheckEnum(Package, FindMember(Spans, TEXT("Interpolation")), TEXT("EAnimInterpolationType::"),
	                 bStep ? TEXT("Step") : TEXT("Linear"), !bStep);
}

bool CheckAdditive(const FPortablePackage& Package, const FPortableExport& Export, TConstArrayView<FPropertySpan> Spans,
                   const FSequenceHeader& Header)
{
	constexpr const TCHAR* Modes[] = {TEXT("AAT_None"), TEXT("AAT_LocalSpaceBase"),
	                                  TEXT("AAT_RotationOffsetMeshSpace")};
	if (!CheckEnum(Package, FindMember(Spans, TEXT("AdditiveAnimType")), TEXT("EAdditiveAnimationType::"),
	               Modes[Header.Additive], Header.Additive == 0))
	{
		return false;
	}
	if (!Header.Additive)
	{
		return true;
	}
	constexpr const TCHAR* Bases[] = {TEXT("ABPT_None"), TEXT("ABPT_RefPose"), TEXT("ABPT_AnimScaled"),
	                                  TEXT("ABPT_AnimFrame"), TEXT("ABPT_LocalAnimFrame")};
	if (!CheckEnum(Package, FindMember(Spans, TEXT("RefPoseType")), TEXT("EAdditiveBasePoseType::"),
	               Bases[Header.BasePose], false))
	{
		return false;
	}
	if ((Header.BasePose == 2 || Header.BasePose == 3) &&
	    !CheckObjectReference(Package, Export, FindMember(Spans, TEXT("RefPoseSeq")), TEXT("AnimSequence")))
	{
		return false;
	}
	if (Header.BasePose >= 3)
	{
		const auto* Frame = FindMember(Spans, TEXT("RefFrameIndex"));
		return Frame ? Frame->Type == TEXT("IntProperty") && Frame->Size == 4 && Frame->Relocations.IsEmpty() &&
		                   FPlatformMemory::ReadUnaligned<int32>(Export.Data.GetData() + Frame->Offset) ==
		                       Header.BaseFrame
		             : Header.BaseFrame == 0;
	}
	return true;
}

bool CheckTracks(const FPortablePackage& Package, const FPortableExport& Export, const FSequenceHeader& Header,
                 FArchive& Reader, uint32 Revision)
{
	FString Path = Export.ObjectName;
	const FPortableExport* Parent = &Export;
	while (Parent->Outer > 0)
	{
		Parent = &Package.Exports[Parent->Outer - 1];
		Path = Parent->ObjectName + (Parent->Outer ? TEXT(".") : TEXT(":")) + Path;
		if (Path.Len() > 4096)
		{
			return false;
		}
	}
	Path = Package.PackageName + TEXT(".") + Path + (Export.Outer ? TEXT(".") : TEXT(":")) + CurveSettingsName +
	       TEXT(".") + CurveCodecName;
	const FTCHARToUTF8 Expected(*Path);
	int32 PathBytes = 0;
	Reader << PathBytes;
	if (Reader.IsError() || PathBytes != Expected.Length() || PathBytes > 4096 ||
	    PathBytes > Reader.TotalSize() - Reader.Tell())
	{
		return false;
	}
	ANSICHAR Actual[4096];
	Reader.Serialize(Actual, PathBytes);
	if (Reader.IsError() || FMemory::Memcmp(Actual, Expected.Get(), PathBytes) != 0)
	{
		return false;
	}
	if (Revision == RateVersion)
	{
		FRateStream Streams[TargetCount];
		return ReadRateStreams(Reader, Header, Streams);
	}
	if (Header.TrackBytes() > Reader.TotalSize() - Reader.Tell())
	{
		return false;
	}
	int32 Previous = INDEX_NONE;
	for (int32 I = 0; I < Header.Tracks; ++I)
	{
		int32 Bone = INDEX_NONE;
		Reader << Bone;
		if (Bone <= Previous || Bone >= Header.Bones || (I == 0 && (Bone == 0) != ((Header.Flags & RootTrack) != 0)))
		{
			return false;
		}
		Previous = Bone;
		Reader.Seek(Reader.Tell() + 40LL * Header.Keys);
	}
	return !Reader.IsError();
}

bool ValidTail(const FPortableExport& Export, const FSequenceHeader& Header)
{
	// The tagged stream is followed by an optional object GUID, skeleton GUID,
	// two strip flags, the compressed-data boolean and the resource marker.
	const int32 Size = Export.Data.Num() - Export.ScriptEnd;
	if (Size != 27 && Size != 43)
	{
		return false;
	}
	const uint8* Tail = Export.Data.GetData() + Export.ScriptEnd;
	if (FPlatformMemory::ReadUnaligned<uint32>(Tail) != (Size == 43 ? 1u : 0u))
	{
		return false;
	}
	const uint8* Flags = Tail + Size - 7;
	FMemoryReaderView GuidReader(MakeArrayView(Flags - 16, 16), true);
	FGuid Skeleton;
	GuidReader << Skeleton;
	if (GuidReader.IsError() || Skeleton != Header.SkeletonGuid)
	{
		return false;
	}
	return (Flags[0] == 1 || Flags[0] == 5) && Flags[1] == 0 &&
	       FPlatformMemory::ReadUnaligned<uint32>(Flags + 2) == 1 && !Export.Relocations.IsEmpty() &&
	       Export.Relocations.Last().Offset == Export.Data.Num() - 1 &&
	       Export.Relocations.Last().Kind == ERelocation::Resource &&
	       (Export.Relocations.Num() == 1 || Export.Relocations.Last(1).Offset < Export.ScriptEnd);
}
} // namespace

bool ValidateAnimationLayout(const FPortablePackage& Package, const FPortableExport& Export, const FResourceSlot& Slot,
                             TConstArrayView<FPropertySpan> Spans, FString& Error)
{
	FMemoryReader Reader(Slot.Input, true);
	FSequenceHeader Header;
	if (!Slot.Dependencies.IsEmpty() || Slot.Input.Num() > MaxBytes || !Header.Serialize(Reader, Slot.Version) ||
	    !ValidTail(Export, Header) || !CheckPlayback(Package, Export, Spans, Header) ||
	    !CheckAdditive(Package, Export, Spans, Header) || !CheckTracks(Package, Export, Header, Reader, Slot.Version) ||
	    !CheckCodec(Package, Export, Spans, true, Error) || !CheckCodec(Package, Export, Spans, false, Error))
	{
		if (Error.IsEmpty())
		{
			Error = TEXT("Invalid animation data, settings exports or codec preload order in ") + Export.ObjectName;
		}
		return false;
	}
	return true;
}
} // namespace ModContent::AnimWire
