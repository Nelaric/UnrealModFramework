// Copyright (c) 2026 Nelaric Contributors
/** @file ModAnimationStreams.h
 * @brief Validated ranges of bone samples and rich curves for each rate.
 */
#pragma once

#include "Animation/ModAnimationFormat.h"

/// Animation streams shared by admission and target compression.
namespace ModContent::AnimWire
{
/// Absolute byte ranges within one animation resource.
struct FRateStream
{
	/// Beginning of the ordered bone tracks.
	int64 TrackStart = 0;
	/// First byte following the last track.
	int64 TrackEnd = 0;
	/// Beginning of the per-rate or shared rich curves.
	int64 CurveStart = 0;
	/// First byte following the last curve.
	int64 CurveEnd = 0;
};

/** @brief Reads all distinct rates and resolves the ranges for each target.
 * @param Reader Resource archive positioned after the curve codec path.
 * @param Header Validated sequence metadata from this resource.
 * @param Out Target ranges in wire order. Unchanged on failure.
 * @pre The header carries independently sampled rate streams.
 * @validation Checks block lengths, sample values, bone maps, curve names
 * and keys for every rate, including rates unused by the running game.
 * @return True if the streams consume the remainder of the resource.
 * @post On success equal rates share the same byte ranges.
 */
MODCONTENTFORMAT_API bool ReadRateStreams(FArchive& Reader, const FSequenceHeader& Header,
                                          FRateStream (&Out)[TargetCount]);
} // namespace ModContent::AnimWire
