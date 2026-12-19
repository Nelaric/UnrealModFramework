// Copyright (c) 2026 Nelaric Contributors
/** @file ModNiagaraScriptData.h
 * @brief Reads installed Niagara exports and their package name maps.
 */
#pragma once

#include "CoreMinimal.h"

/// Native package input for the shader map reader.
namespace ModContent::NiagaraMaps
{
/// A single cooked script and the package-local names used by it.
struct FScriptData
{
	/// The exact byte range occupied by the script export.
	TArray<uint8> Bytes;
	/// Plain names indexed by the serialized FName records.
	TArray<FName> Names;
};

/** @brief Resolves one script by its full export ancestry.
 * @param PackageName Approved mounted package.
 * @param AssetName Top-level system export.
 * @param Script Relative path of the resolved GPU script.
 * @param IsCancelled Reports cancellation or deadline expiry.
 * @param Out Receives the export and package-local names.
 * @param Error Receives the first resolution failure.
 * @pre Only pass names obtained from the installed host registry.
 * @return True if exactly one native script was located and read.
 */
bool ReadScriptData(FName PackageName, FName AssetName, const FString& Script, TFunctionRef<bool()> IsCancelled,
                    FScriptData& Out, FString& Error);
} // namespace ModContent::NiagaraMaps
