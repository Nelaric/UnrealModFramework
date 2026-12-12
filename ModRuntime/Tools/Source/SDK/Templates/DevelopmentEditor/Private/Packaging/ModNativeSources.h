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
/// Owns frozen C++ sources, generated registration and WASM records.
struct FModNativeSources
{
	/// Public SDK headers used by staged sources.
	FString SDKHeaders;
	/// Private snapshot of the selected project and module sources.
	FString Root;
	/// Directory containing the generated registration unit.
	FString Generated;
	/// Translation units selected for WASM compilation.
	TArray<FString> Units;
	/// Include search paths for staged module sources.
	TArray<FString> IncludeDirectories;
	/// Module export macros encountered in the selected source tree.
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

/** @brief Freezes selected C++ sources and emits a WASM registration unit.
 * @param SDK Installed author SDK root supplying the public headers.
 * @param Work Private workspace for snapshots and generated files.
 * @param OutSources Receives the prepared sources and implementation
 * records.
 * @param OutInventory Appends records for files included in this snapshot.
 * @param OutError Receives the diagnostic for a failed preparation.
 * @return True once the source inventory is ready for packaging.
 * @failure Clears OutSources and rolls back this call's inventory entries.
 */
bool PrepareModNativeSources(const FString& SDK, const FString& Work, FModNativeSources& OutSources,
                             TArray<TSharedPtr<FJsonValue>>& OutInventory, FString& OutError);
/** @brief Declares staged implementations and their extension dependencies.
 * @param Sources Frozen source inventory and discovered callbacks.
 * @param Settings SDK settings containing the available extensions.
 * @return JSON contract for the selected implementations and extensions.
 */
TSharedRef<FJsonObject> DeclareNativeContracts(const FModNativeSources& Sources, const FJsonObject& Settings);
} // namespace Mod::Editor
