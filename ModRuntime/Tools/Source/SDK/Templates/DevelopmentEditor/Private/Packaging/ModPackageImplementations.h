// Copyright (c) 2026 Nelaric Contributors
/** @file ModPackageImplementations.h
 * @brief Records behavior declarations in the author editor's Mod archive.
 */
#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class FJsonValue;

/// Author-side mapping between implementation declarations and SDK contracts.
namespace Mod::Editor
{
/** @brief Appends migrated SDK Blueprints to the WASM declarations.
 * @param Migrated Original package names mapped into the Mod namespace.
 * @param Implementations Receives concrete behaviors after any WASM entries.
 * @param OutError Diagnostic identifying the invalid class or contract.
 * @pre Called on the game thread after migration.
 * @validation Checks generated classes, published parents and callbacks.
 * @return False on inconsistent declarations. Discard partial results.
 */
bool CollectModBlueprints(const TMap<FName, FString>& Migrated, TArray<TSharedPtr<FJsonValue>>& Implementations,
                          FString& OutError);

/** @brief Merges generated requirements into the optional author manifest.
 * @param Generated Extension fields without the implementation array.
 * @param Implementations Combined declarations borrowed for this call.
 * @param Extensions May stay null for content without declarations.
 * @validation Checks callback identities, signatures and entry limits.
 * @return False on conflicts or invalid declarations. Discard partial data.
 */
bool MergeModContracts(const FJsonObject& Generated, const TArray<TSharedPtr<FJsonValue>>& Implementations,
                       TSharedPtr<FJsonObject>& Extensions);
} // namespace Mod::Editor
