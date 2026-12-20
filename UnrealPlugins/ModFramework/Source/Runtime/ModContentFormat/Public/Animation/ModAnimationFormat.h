// Copyright (c) 2026 Nelaric Contributors
/** @file ModAnimationFormat.h
 * @brief Bounds and wire fields shared by animation sampling and native
 * compression.
 * @details The slot stores local-space samples, never codec byte streams or
 * process-local FName values.
 */
#pragma once

#include "CoreMinimal.h"
#include "Misc/FrameRate.h"
#include "ModPerPlatformProperty.h"

#include <numeric>

/// Versioned semantic animation stream shared with the author editor.
namespace ModContent::AnimWire
{
/// Revision including the sampling grid and five target frame rates.
inline constexpr uint32 Version = 2;
/// Revision with a compact track block per distinct target sampling rate.
inline constexpr uint32 RateVersion = 3;

/// Each set bit selects a full key array in place of a constant sample.
enum EChannelMask : uint8
{
	/// Position XYZ triples.
	DenseTranslation = 1,
	/// Normalized XYZW quaternions.
	DenseRotation = 2,
	/// Scale XYZ triples.
	DenseScale = 4,
	/// Only these channel flags are part of the revision three protocol.
	DenseChannels = DenseTranslation | DenseRotation | DenseScale
};

/// Number of rates in the same wire order used by tagged scalar properties.
inline constexpr int32 TargetCount = static_cast<int32>(UE_ARRAY_COUNT(PerPlatform::Targets));
/// Maximum bytes in one input, including rich curves and names.
inline constexpr int32 MaxBytes = 128 * 1024 * 1024;
/// Bounded independent channels. Runtime track pairs carry 16-bit indices.
inline constexpr int32 MaxChannels = MAX_int16;
/// Limit the number of time samples traversed for a single track or curve.
inline constexpr int32 MaxSamples = 1 << 20;
/** @brief The embedded bone codec's handle is its direct child name under the
 * settings export.
 */
inline constexpr TCHAR BoneCodecName[] = TEXT("ModBitwiseTracks");
/// Settings exported as a private child of the sequence.
inline constexpr TCHAR BoneSettingsName[] = TEXT("ModSequenceBones");
/// Settings owning the rich curve decoder in the sequence namespace.
inline constexpr TCHAR CurveSettingsName[] = TEXT("ModSequenceCurves");
/// The matching curve codec is the only entry in its owning settings.
inline constexpr TCHAR CurveCodecName[] = TEXT("ModRichCurves");

/** @brief Playback properties that affect the relationship between samples
 * and the native sequence.
 */
enum ESequenceFlags : uint8
{
	/// Native extraction is enabled.
	EnableRootMotion = 1,
	/// Lock the root even during ordinary playback.
	ForceRootLock = 2,
	/// Discard scale before extracting a relative root transform.
	NormalizedRootScale = 4,
	/// The native player uses the preceding frame between keys.
	StepInterpolation = 8,
	/// The first track maps to skeleton bone zero.
	RootTrack = 16
};

/** @brief Sample timing, skeleton and playback metadata preceding tracks and
 * curves.
 * @details Revision two stores all keys on a common grid. Revision three
 * retains the source timing and stores the exact samples at each distinct
 * rate. Both representations preserve the duration on every target.
 */
struct FSequenceHeader
{
	/// Number of sample instants including both ends of the sequence.
	int32 Keys = 0;
	/// Number of bones in the source skeleton including virtual bones.
	int32 Bones = 0;
	/// Number of animated skeleton entries.
	int32 Tracks = 0;
	/// Number of independently timed curves.
	int32 Curves = 0;
	/// Common sampling grid in revision two, source rate in revision three.
	FFrameRate Grid;
	/// Frame rates selected by UE platform and group overrides, in wire order.
	FFrameRate Rates[TargetCount];
	/// Identity of the skeleton against which the track map was evaluated.
	FGuid SkeletonGuid;
	/// Root motion, interpolation and root track flags.
	uint8 Flags = 0;
	/// UE additive mode, zero for an absolute animation.
	uint8 Additive = 0;
	/// Additive reference pose type. Zero for an absolute animation.
	uint8 BasePose = 0;
	/// Root position policy applied by the native evaluator.
	uint8 RootLock = 0;
	/// Authored base frame for a frame-relative additive clip.
	int32 BaseFrame = 0;

	/** @brief Finds the exact spacing between selected samples on the common
	 * grid.
	 * @param Target Frame rate for a game platform.
	 * @return Positive source-key stride, or zero for an unrepresentable
	 * interval.
	 */
	int32 Stride(const FFrameRate& Target) const
	{
		if (Keys < 2 || Grid.Numerator <= 0 || Grid.Denominator <= 0 || Target.Numerator <= 0 ||
		    Target.Denominator <= 0)
		{
			return 0;
		}
		const int64 Top = static_cast<int64>(Grid.Numerator) * Target.Denominator;
		const int64 Bottom = static_cast<int64>(Grid.Denominator) * Target.Numerator;
		const int64 Step = Top / Bottom;
		return Top % Bottom == 0 && Step > 0 && Step < Keys && (Keys - 1) % Step == 0 ? static_cast<int32>(Step) : 0;
	}

	/** @brief Validates the common grid against all target sample rates.
	 * @return True when both endpoints lie on each target's frame boundaries.
	 */
	bool ValidGrid() const
	{
		if (Keys < 2 || Keys > MaxSamples || Grid.Numerator <= 0 || Grid.Denominator <= 0)
		{
			return false;
		}
		for (const FFrameRate& Rate : Rates)
		{
			if (Stride(Rate) == 0)
			{
				return false;
			}
		}
		return true;
	}

	/** @brief Finds the first target using the same rational sample rate.
	 * @param Target Index in the fixed platform table.
	 * @return Index of the shared rate block or INDEX_NONE for invalid input.
	 */
	int32 RateOwner(int32 Target) const
	{
		if (Target < 0 || Target >= TargetCount || Rates[Target].Numerator <= 0 || Rates[Target].Denominator <= 0)
		{
			return INDEX_NONE;
		}
		const FFrameRate& Rate = Rates[Target];
		for (int32 Index = 0; Index < Target; ++Index)
		{
			if (static_cast<int64>(Rate.Numerator) * Rates[Index].Denominator ==
			    static_cast<int64>(Rates[Index].Numerator) * Rate.Denominator)
			{
				return Index;
			}
		}
		return Target;
	}

	/** @brief Converts source intervals to one target rate exactly.
	 * @param Target Index in the fixed platform table.
	 * @return Number of keys including both ends, or zero for a fractional
	 * frame, invalid rate or oversized result.
	 * @details Reduce the ratio before multiplying by the frame count.
	 * Large independent denominators need no shared tick frequency.
	 */
	int32 KeysForTarget(int32 Target) const
	{
		if (Target < 0 || Target >= TargetCount || Keys < 2 || Keys > MaxSamples || Grid.Numerator <= 0 ||
		    Grid.Denominator <= 0 || Rates[Target].Numerator <= 0 || Rates[Target].Denominator <= 0)
		{
			return 0;
		}
		const FFrameRate& Rate = Rates[Target];
		const int64 Top = static_cast<int64>(Rate.Numerator) * Grid.Denominator;
		const int64 Bottom = static_cast<int64>(Rate.Denominator) * Grid.Numerator;
		const int64 Divisor = std::gcd(Top, Bottom);
		const int64 Denominator = Bottom / Divisor;
		if ((Keys - 1) % Denominator)
		{
			return 0;
		}
		const int64 Groups = (Keys - 1) / Denominator;
		const int64 Numerator = Top / Divisor;
		return Numerator > (MaxSamples - 1) / Groups ? 0 : static_cast<int32>(Groups * Numerator + 1);
	}

	/** @brief Checks the maximum expansion of each independent rate block.
	 * @pre Bone and curve counts have passed their individual limits.
	 * @return True if every host can build its own bounded set of samples.
	 */
	bool ValidRates() const
	{
		for (int32 Target = 0; Target < TargetCount; ++Target)
		{
			const int32 Count = KeysForTarget(Target);
			if (Count < 2 || static_cast<int64>(Tracks) * (4 + 40 * Count) > MaxBytes ||
			    (Additive && static_cast<int64>(Curves) * Count * 32 > MaxBytes))
			{
				return false;
			}
		}
		return true;
	}

	/** @brief Computes dense revision two track bytes without curves.
	 * @pre Keys and Tracks have passed their individual bounds.
	 * @return Bytes for a bone index and ten binary32 components per sample in
	 * each track.
	 */
	int64 TrackBytes() const
	{
		return static_cast<int64>(Tracks) * (4 + 40 * Keys);
	}

	/** @brief Transfers and validates the versioned sampling description.
	 * @param Archive Persistent reader or writer owned by the caller.
	 * @param Revision Version from the enclosing animation slot.
	 * @return False for truncation, invalid modes or an excessive resource
	 * budget.
	 */
	bool Serialize(FArchive& Archive, uint32 Revision)
	{
		if (Revision != Version && Revision != RateVersion)
		{
			return false;
		}
		Archive << Keys << Bones << Tracks << Curves << Grid;
		for (FFrameRate& Rate : Rates)
		{
			Archive << Rate;
		}
		Archive << SkeletonGuid << Flags << Additive << BasePose << RootLock << BaseFrame;
		if (Archive.IsError() || !SkeletonGuid.IsValid() || Bones < 1 || Bones > MaxChannels || Tracks < 0 ||
		    Tracks > Bones || Curves < 0 || Curves > MaxChannels || (Flags & ~31u) || RootLock > 2 || Additive > 2 ||
		    BasePose > 4 || (BasePose == 0) != (Additive == 0) || (BasePose < 3 && BaseFrame != 0))
		{
			return false;
		}
		if ((Additive && (Tracks != Bones || !(Flags & RootTrack))) || ((Flags & RootTrack) && !Tracks))
		{
			return false;
		}
		if (Revision == RateVersion)
		{
			return ValidRates();
		}
		return ValidGrid() && TrackBytes() <= MaxBytes &&
		       (!Additive || static_cast<int64>(Curves) * Keys * 32 <= MaxBytes);
	}
};

/** @brief Curve inputs retain interpolation and tangent weights without
 * depending on the layout of FRichCurveKey.
 */
struct FCurveSample
{
	/// Time since the start of the sequence in seconds.
	float Time = 0;
	/// Animated attribute value.
	float Value = 0;
	/// Slope on the incoming segment.
	float Arrive = 0;
	/// Slope on the outgoing segment.
	float Leave = 0;
	/// Length of the incoming tangent handle.
	float ArriveWeight = 0;
	/// Length of the outgoing tangent handle.
	float LeaveWeight = 0;
	/// Unreal rich curve interpolation mode.
	uint8 Interpolation = 0;
	/// Unreal rich curve tangent weight mode.
	uint8 WeightMode = 0;

	/** @brief Reads or writes one key and checks its finite numeric
	 * representation.
	 * @param Archive Persistent wire stream.
	 * @return False for a truncated key or a nonfinite field. The adapter checks
	 * engine enum ranges.
	 */
	bool Serialize(FArchive& Archive)
	{
		Archive << Time << Value << Arrive << Leave << ArriveWeight << LeaveWeight << Interpolation << WeightMode;
		return !Archive.IsError() && FMath::IsFinite(Time) && FMath::IsFinite(Value) && FMath::IsFinite(Arrive) &&
		       FMath::IsFinite(Leave) && FMath::IsFinite(ArriveWeight) && FMath::IsFinite(LeaveWeight);
	}
};
} // namespace ModContent::AnimWire
