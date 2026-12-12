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

/// Versioned semantic animation stream shared with the author editor.
namespace ModContent::AnimWire
{
/// Revision including the sampling grid and five target frame rates.
inline constexpr uint32 Version = 2;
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
 * @details Every target interval is an exact multiple of a shared sampling
 * interval.
 * Relative timing never depends on the clock or floating-point precision of
 * the authoring host.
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
	/// Sampling grid shared by all outputs including the source model.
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

	/** @brief Computes the track bytes, excluding the header and curves.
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
	 * @return False for truncation, invalid modes or an excessive resource
	 * budget.
	 */
	bool Serialize(FArchive& Archive)
	{
		Archive << Keys << Bones << Tracks << Curves << Grid;
		for (FFrameRate& Rate : Rates)
		{
			Archive << Rate;
		}
		Archive << SkeletonGuid << Flags << Additive << BasePose << RootLock << BaseFrame;
		if (Archive.IsError() || !ValidGrid() || !SkeletonGuid.IsValid() || Bones < 1 || Bones > MaxChannels ||
		    Tracks < 0 || Tracks > Bones || Curves < 0 || Curves > MaxChannels || TrackBytes() > MaxBytes ||
		    (Flags & ~31u) || RootLock > 2 || Additive > 2 || BasePose > 4 || (BasePose == 0) != (Additive == 0) ||
		    (BasePose < 3 && BaseFrame != 0))
		{
			return false;
		}
		// Additive tracks are baked for every bone and their curves may need
		// resampling at every frame. Bound that work before allocating anything.
		if (Additive && (Tracks != Bones || !(Flags & RootTrack) || static_cast<int64>(Curves) * Keys * 32 > MaxBytes))
		{
			return false;
		}
		return !(Flags & RootTrack) || Tracks > 0;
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
