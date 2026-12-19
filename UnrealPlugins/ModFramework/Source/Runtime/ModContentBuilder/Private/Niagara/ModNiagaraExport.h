// Copyright (c) 2026 Nelaric Contributors
/** @file ModNiagaraExport.h
 * @brief Extracts a host Niagara script's target shader stream.
 */
#pragma once

#include "ModContentBuilder.h"

/// Native Niagara shader selection on a package preparation worker.
namespace ModContent::NiagaraMaps
{
/** @brief Selects the installed shader map for a resolved GPU script.
 * @param PackageName Registry-approved system package in the game.
 * @param AssetName Top-level Niagara system in that package.
 * @param Script Object path relative to the loaded system.
 * @param BaseHash Compile hash of the matching host script.
 * @param Platform Name of the active shader platform.
 * @param IsCancelled Reports cancellation or deadline expiry.
 * @param Out Receives one native map and its local name fixups.
 * @param Error Receives the first lookup or validation failure.
 * @pre The game thread matched the script identity and bindings.
 * @post Failure leaves Out unchanged.
 * @return True if a unique, complete program is available.
 */
bool SelectCookedShaderMaps(FName PackageName, FName AssetName, const FString& Script, TConstArrayView<uint8> BaseHash,
                            FName Platform, TFunctionRef<bool()> IsCancelled, FResourceArtifact& Out, FString& Error);
} // namespace ModContent::NiagaraMaps
