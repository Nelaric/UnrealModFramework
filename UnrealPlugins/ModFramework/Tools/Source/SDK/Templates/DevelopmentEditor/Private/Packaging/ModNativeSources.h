// Copyright (c) 2026 Nelaric Contributors
/** @file ModNativeSources.h
 * @brief Discovers author sources selected for native packaging.
 * @details Part of ModTool's author SDK templates.
 */
#pragma once

#include "CoreMinimal.h"
#include "ModAssetReference.h"

class FJsonObject;
class FJsonValue;

namespace Mod::Editor
{
struct FAuthorServices;

/** @brief Owns frozen C++ sources, generated registration unit and WASM
 * implementation records.
 */
struct FModNativeSources
{
	/// Records the SDK headers selected for the mod native sources.
	FString SDKHeaders;
	/// Filesystem location for root used by the mod native sources.
	FString Root;
	/// Records the generated selected for the mod native sources.
	FString Generated;
	/// Collection of units tracked by the mod native sources.
	TArray<FString> Units;
	/// Selected frozen files, including headers that declare asset fields.
	TArray<FString> AssetSources;
	/// Collection of include directories tracked by the mod native sources.
	TArray<FString> IncludeDirectories;
	/// Collection of module API macros tracked by the mod native sources.
	TArray<FString> ModuleAPIMacros;
	/// Discovered source bases, for inventory only. They never identify instances.
	TSet<FString> ReflectedBases;
	/// One entry per concrete SDK implementation, including its own callbacks.
	TArray<TSharedPtr<FJsonValue>> Implementations;
	/// Collection of identifiers tracked by the mod native sources.
	TSet<FString> Identifiers;
	/// Collection of string literals tracked by the mod native sources.
	TSet<FString> StringLiterals;
	/// Flag consulted when handling reflected in the mod native sources.
	bool bReflected = false;
};

/** @brief Read typed asset literals from the selected C++ files.
 * @param SDK Installed SDK directory for source selection.
 * @param Native Frozen build inputs or an empty snapshot for the picker.
 * @param Out Shared asset declarations.
 * @param Error Receives the file and line on malformed input.
 * @return Whether all declarations were accepted.
 */
bool CollectNativeAssetReferences(const FString& SDK, const FModNativeSources& Native, FAssetReferences& Out,
                                  FString& Error);

/** @brief Freezes SDK sources and emits a single WASM registration unit.
 * @failure Clears prepared output and rolls back this call's inventory
 * entries.
 * @param SDK SDK supplied for the current operation.
 * @param Work Work supplied for the current operation.
 * @param Services Collect public functions and actual imported dependencies.
 * @param OutSources Destination for the sources.
 * @param OutInventory Destination for the inventory.
 * @param OutError Destination for the error.
 * @return True on success, or false when the operation cannot complete.
 */
bool PrepareModNativeSources(const FString& SDK, const FString& Work, FAuthorServices& Services,
                             FModNativeSources& OutSources, TArray<TSharedPtr<FJsonValue>>& OutInventory,
                             FString& OutError);
/** @brief Returns the staged implementations and their extension dependencies.
 * @param Sources Sources supplied for the current operation.
 * @param Settings Settings supplied for the current operation.
 * @return Shared ref result for declare native contracts.
 */
TSharedRef<FJsonObject> DeclareNativeContracts(const FModNativeSources& Sources, const FJsonObject& Settings);
} // namespace Mod::Editor
