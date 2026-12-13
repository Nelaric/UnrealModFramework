// Copyright (c) 2026 Nelaric Contributors
/** @file ModAudioBuilder.h
 * @brief Specializes portable samples for the native SoundWave decoder and
 * stream cache.
 */
#pragma once

#include "ModContentBuilder.h"

/// Runtime content builders without authoring tool dependencies.
namespace ModContent
{
/** @brief Captures audio decoder support, stream budget and resampling
 * ceilings on the game thread.
 * @param Profile Receives the host's audio settings. A zero chunk size
 * disables unsupported configurations.
 */
void CaptureAudioProfile(FModPlatformProfile& Profile);

/** @brief Writes the cooked header for an unsampled mixer source.
 * @param Slot Descriptor belonging to one native SoundSourceBus.
 * @param Profile Immutable runtime streaming layout.
 * @param Out Receives the cooked flags, optional format count and GUID.
 * @param Error Receives a diagnostic on failure.
 * @return True for a complete source bus header.
 */
bool BuildSourceBus(const FResourceSlot& Slot, const FModPlatformProfile& Profile, FResourceArtifact& Out,
                    FString& Error);

/** @brief Encodes one SoundWave data stream following its SoundBase
 * properties.
 * @param Slot SoundWave resource from a validated package.
 * @param Profile Immutable runtime capability snapshot.
 * @param Out Receives native metadata, inline data, external samples and
 * resource-local name and bulk offsets on success.
 * @param Error Receives a diagnostic on failure.
 * @return False for unsupported layouts, malformed samples or failed
 * conversion. Out is unchanged on failure.
 */
bool BuildAudio(const FResourceSlot& Slot, const FModPlatformProfile& Profile, FResourceArtifact& Out, FString& Error);
} // namespace ModContent
