// Copyright (c) 2026 Nelaric Contributors
/** @file ModMaterialExport.h
 * @brief Bounded reads of a trusted material export from host packages.
 */
#pragma once

#include "CoreMinimal.h"

/// Package lookup for resolved material programs.
namespace ModContent::MaterialMaps
{
struct FProgram;

/// The temporary export and every selected program have this size limit.
inline constexpr int32 MaxMaterialExportBytes = 64 * 1024 * 1024;

/** @brief Reads a single top-level export from the installed game.
 * @param Program Package and asset names from a loaded host template.
 * @param IsCancelled Reports cancellation or deadline expiry.
 * @param Out Receives the native export payload without package headers.
 * @param Error Receives the reason the source could not be resolved.
 * @pre Called on a worker with a registry-approved host identity.
 * @validation Rejects redirects, ambiguous exports, class mismatches,
 * invalid byte ranges, and missing or malformed host package tables.
 * @return True only for the complete requested material export.
 */
bool ReadCookedExport(const FProgram& Program, TFunctionRef<bool()> IsCancelled, TArray<uint8>& Out, FString& Error);
} // namespace ModContent::MaterialMaps
