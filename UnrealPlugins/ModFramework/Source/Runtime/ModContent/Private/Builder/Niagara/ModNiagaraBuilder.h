// Copyright (c) 2026 Nelaric Contributors
/** @file ModNiagaraBuilder.h
 * @brief Binds compute programs to cooked Niagara system exports.
 */
#pragma once

#include "ModContentBuilder.h"
#include "UObject/SoftObjectPath.h"

/// Native compute programs resolved from the host installation.
namespace ModContent
{
/** @brief Captures the requested script identities on the game thread.
 * @param Profile Active renderer settings and output catalog.
 * @param Requests Script binding digests grouped by system object path.
 * @param Paths Registry-owned assets kept resident by the caller.
 * @param Error Receives the first unmatched binding.
 * @return True when all requested scripts match their loaded owners.
 */
bool CaptureNiagaraMaps(FModPlatformProfile& Profile, const TMap<FString, TMap<FString, FString>>& Requests,
                        TConstArrayView<FSoftObjectPath> Paths, FString& Error);

/** @brief Reads target-specific native maps from trusted packages.
 * @param Profile Frozen script identities and output streams.
 * @param IsCancelled Reports cancellation or deadline expiration.
 * @param Error Receives a package or shader compatibility error.
 * @return True with a complete catalog or no compute requests.
 */
bool PrepareNiagaraStreams(FModPlatformProfile& Profile, TFunctionRef<bool()> IsCancelled, FString& Error);

/** @brief Adds all target compute program inputs to the resource key.
 * @param Profile Host target and authenticated program catalog.
 * @param Fields Receives the target-specific cache identity fields.
 */
void NiagaraSettings(const FModPlatformProfile& Profile, TArray<FString>& Fields);

/** @brief Generates a native shader array with package name fixups.
 * @param Slot Program binding from the validated portable script.
 * @param Profile Prepared host shader catalog.
 * @param Out Receives a relocatable native stream on success.
 * @param Error Receives the first missing or incompatible program.
 * @return False if the host has no exact native program.
 */
bool BuildNiagaraProgram(const FResourceSlot& Slot, const FModPlatformProfile& Profile, FResourceArtifact& Out,
                         FString& Error);
} // namespace ModContent
