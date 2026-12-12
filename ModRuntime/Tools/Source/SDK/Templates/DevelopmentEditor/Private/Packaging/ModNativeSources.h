// Copyright (c) 2026 Nelaric Contributors
/** @file ModNativeSources.h
 * @brief Discovers author sources selected for native packaging.
 * @details Part of ModTool's author SDK templates.
 */
#pragma once

#include "CoreMinimal.h"

class FJsonObject;

/// Source discovery and SDK declarations shared by the desktop builds.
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

/** @brief Copies the author's native sources to the workspace and generates
 * registrations.
 * @param SDK Root of the installed author SDK.
 * @param Work Private packaging directory.
 * @param OutSources Receives the shared compile inputs. Empty units
 * indicate a content-only package.
 * @param OutError Reason for failure.
 * @validation Checks source paths, copies, reflection declarations and
 * required SDK headers.
 * @failure The caller owns any partial workspace. Discard OutSources.
 * @return True when source discovery and generation completed.
 */
bool PrepareModNativeSources(const FString& SDK, const FString& Work, FModNativeSources& OutSources, FString& OutError);
/** @brief Infers schema 3 contract declarations from staged code and SDK
 * signatures.
 * @param Sources Successfully prepared native sources.
 * @param Settings Embedded author SDK definitions.
 * @return Extension declarations for packages without an author-supplied
 * manifest.
 */
TSharedRef<FJsonObject> DeclareNativeContracts(const FModNativeSources& Sources, const FJsonObject& Settings);
} // namespace Mod::Editor
