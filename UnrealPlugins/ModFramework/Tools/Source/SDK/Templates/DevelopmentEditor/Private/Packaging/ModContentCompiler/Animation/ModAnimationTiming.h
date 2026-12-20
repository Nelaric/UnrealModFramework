// Copyright (c) 2026 Nelaric Contributors
/** @file ModAnimationTiming.h
 * @brief Resolves per-platform sample rates for a fixed clip duration.
 */
#pragma once

#include "UObject/PerPlatformProperties.h"

/// Animation sampling during portable export.
namespace Mod::Editor
{
/** @brief Computes the default key count used for frame stripping.
 * @param Source Validated data model frame rate.
 * @param Frames Number of source intervals.
 * @param Rate Default sequence rate before platform overrides.
 * @return Number of keys including both endpoints or zero if out of range.
 */
int32 DefaultAnimationKeys(const FFrameRate& Source, int32 Frames, const FFrameRate& Rate);

/** @brief Aligns each target's final sample with the source endpoint.
 * @param Source Frame rate of the animation data model.
 * @param Frames Number of source intervals, excluding the initial key.
 * @param Authored Original default, group and platform rates.
 * @param Resolved Rates to use for sampling and property serialization.
 * @param Error Diagnostic prefix for the caller to append the asset path.
 * @return True if every target can represent the full duration.
 * @failure Leaves Resolved unchanged.
 */
bool ResolveAnimationRates(const FFrameRate& Source, int32 Frames, const FPerPlatformFrameRate& Authored,
                           FPerPlatformFrameRate& Resolved, FString& Error);
} // namespace Mod::Editor
