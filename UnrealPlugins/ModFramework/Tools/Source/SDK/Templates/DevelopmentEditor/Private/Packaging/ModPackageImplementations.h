// Copyright (c) 2026 Nelaric Contributors
/** @file ModPackageImplementations.h
 * @brief Collects SDK implementation identities and automatic contracts for
 * the author archive.
 */
#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class FJsonValue;
class IAssetRegistry;

namespace Mod::Editor
{
struct FAuthorServices;
/** @brief Find concrete Blueprint implementations from saved asset tags.
 * @param Registry Asset registry after scanning the saved project.
 * @param Roots Receives project package names for published SDK parents.
 * @return False when the registry cannot enumerate the saved Blueprints.
 */
bool FindModBlueprintRoots(IAssetRegistry& Registry, TSet<FName>& Roots);

/** @brief Append migrated SDK Blueprints on the game thread.
 * @param Migrated Original asset packages mapped to the staged plugin
 * namespace.
 * @param Implementations Receives the asset-backed declarations.
 * @param Services Receives public methods and used dependencies.
 * @param OutError Identifies an invalid parent, missing SDK mapping or
 * unusable class.
 * @return False on inconsistent declarations. Discard the partial
 * collection on failure.
 */
bool CollectModBlueprints(const TMap<FName, FString>& Migrated, TArray<TSharedPtr<FJsonValue>>& Implementations,
                          FAuthorServices& Services, FString& OutError);

/** @brief Merges generated requirements and automatic channels into the
 * optional author manifest.
 * @param Generated Generated extension fields after removing the
 * implementation array.
 * @param Implementations Combined declarations, borrowed until return.
 * @param Extensions Receives the owned extension section. Remains null for
 * ordinary content without declarations.
 * @return False for incompatible signatures or invalid fields. Do not
 * publish partial results.
 */
bool MergeModContracts(const FJsonObject& Generated, const TArray<TSharedPtr<FJsonValue>>& Implementations,
                       TSharedPtr<FJsonObject>& Extensions);
} // namespace Mod::Editor
