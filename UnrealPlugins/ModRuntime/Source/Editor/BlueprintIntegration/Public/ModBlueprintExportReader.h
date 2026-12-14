// Copyright (c) 2026 Nelaric Contributors
/** @file ModBlueprintExportReader.h
 * @brief Reads saved Blueprint exports for discovery and generation.
 * @details Part of the BlueprintIntegration module.
 */
#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Misc/Guid.h"
#include "UObject/NameTypes.h"

class UBlueprint;

/// Reads authored Blueprint exported declarations and their compiled names.
namespace Mod::BlueprintIntegration
{
/** @brief Asset registry tag marking a Blueprint that contains authored
 * exports.
 * @return Text result for export asset tag.
 */
inline const FName ExportAssetTag(TEXT("UMFExports"));

/// Optional identity and module overrides stored on a Blueprint.
struct FExportIdentity
{
	/// Previously published identity to keep when the asset moves or changes name.
	FString TypeId;
	/// Explicit owner when the project has several eligible runtime modules.
	FName Module;
};

/** @brief Reads the identity overrides of an exported asset.
 * @param Blueprint The authoring asset.
 * @param OutIdentity Receives the authored overrides when exports exist.
 * @return Whether the asset contains API, Hook, or Event declarations.
 */
BLUEPRINTINTEGRATION_API bool ReadExportIdentity(const UBlueprint& Blueprint, FExportIdentity& OutIdentity);

/// An authored Blueprint API and its compiled member name.
struct FExportedAPI
{
	/// Persistent identity of the export declaration.
	FGuid Guid;
	/// Stable name published in the SDK.
	FString PublicName;
	/// Name of the compiled member in the Blueprint class.
	FName Function;
	/// Declared API version.
	FString Version;
	/// Authored scope identifier.
	FString Scope;
	/// Authored thread identifier.
	FString Thread;
	/// Permissions required by the export.
	TArray<FString> Permissions;
};

/** @brief Reads the explicit API declarations on a Blueprint.
 * @param Blueprint The loaded authoring asset, accessed on the game thread.
 * @return Declarations owned by that asset.
 */
BLUEPRINTINTEGRATION_API TArray<FExportedAPI> ReadAPIs(const UBlueprint& Blueprint);

/// A saved Blueprint extension declaration and its explicit point usage.
struct FExportedExtension
{
	/// Persistent declaration identity used to find extension points.
	FGuid Guid;
	/// Published Blueprint extension name.
	FName Name;
	/// Export contract version authored on the declaration.
	FString Version;
	/// Permission required to subscribe to this channel.
	FName Permission;
	/// Reflected payload property class used to validate compiled pins.
	FName ScalarProperty;
	/// Declared struct type, empty for other payload forms.
	FString StructPath;
	/// Canonical field descriptions for a supported reflected struct.
	FString StructLayout;
	/// Declared object type, empty for value payloads.
	FString ObjectPath;
	/// Published view id required for an object payload.
	FName ObjectViewId;
	/// Whether this declaration wraps an operation instead of an Event.
	bool bHook = false;
	/// Whether the declaration allows dispatch only on authority.
	bool bAuthorityOnly = true;
	/// Whether the authored payload is supported by the exporter.
	bool bSupportedPayload = false;
	/// Whether a linked execution pin uses this declaration in a graph.
	bool bHasPoint = false;
	/// Whether Event removal may skip a listener in the current dispatch.
	bool bImmediateUnsubscribe = false;
	/// Authored Event source scope.
	FString Scope;
	/// Authored Event delivery rule.
	FString PublishRule;
	/// Hook stages opened by the declaration.
	TArray<FString> Stages;
	/// Hook operations the game permits handlers to request.
	TArray<FString> Operations;
};

/** @brief Reads authored Hook and Event declarations and connected uses.
 * @param Blueprint Loaded authoring asset, accessed on the Game Thread.
 * @return Declarations with reflected payload and point-usage metadata.
 */
BLUEPRINTINTEGRATION_API TArray<FExportedExtension> ReadExtensions(const UBlueprint& Blueprint);
} // namespace Mod::BlueprintIntegration
