// Copyright (c) 2026 Nelaric Contributors
/** @file ModNativeSources.h
 * @brief Discovers author sources selected for native packaging.
 * @details Part of ModTool's author SDK templates.
 */
#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class FJsonValue;

namespace Mod::Editor
{
/// The staged sources and bindings shared by native target builds.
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
	/// Collection of include directories tracked by the mod native sources.
	TArray<FString> IncludeDirectories;
	/// Collection of module API macros tracked by the mod native sources.
	TArray<FString> ModuleAPIMacros;
	/// Collection of reflected bases tracked by the mod native sources.
	TSet<FString> ReflectedBases;
	/// Collection of identifiers tracked by the mod native sources.
	TSet<FString> Identifiers;
	/// Collection of string literals tracked by the mod native sources.
	TSet<FString> StringLiterals;
	/// Flag consulted when handling reflected in the mod native sources.
	bool bReflected = false;
};

/** @brief Freezes standalone C/C++ sources and generates Native SDK
 * registrations.
 * @param SDK SDK supplied for the current operation.
 * @param Work Work supplied for the current operation.
 * @param OutSources Destination for the sources.
 * @param OutInventory Destination for the inventory.
 * @param OutError Destination for the error.
 * @return True on success, or false when the operation cannot complete.
 */
bool PrepareModNativeSources(const FString& SDK, const FString& Work, FModNativeSources& OutSources,
                             TArray<TSharedPtr<FJsonValue>>& OutInventory, FString& OutError);
/** @brief Describes native extensions declared by the staged Mod sources.
 * @param Sources Sources supplied for the current operation.
 * @param Settings Settings supplied for the current operation.
 * @return Shared ref result for declare native contracts.
 */
TSharedRef<FJsonObject> DeclareNativeContracts(const FModNativeSources& Sources, const FJsonObject& Settings);
} // namespace Mod::Editor
