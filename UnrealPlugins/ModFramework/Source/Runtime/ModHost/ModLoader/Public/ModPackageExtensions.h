// Copyright (c) 2026 Nelaric Contributors
/** @file ModPackageExtensions.h
 * @brief Defines version bounds and package extension declarations.
 * @details Part of the ModLoader module.
 */
#pragma once

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Templates/SharedPointer.h"
#include "Containers/UnrealString.h"
#include "UObject/SoftObjectPath.h"

class FJsonObject;

/** @brief Parsed extension references use the same canonical lookup keys as
 * mounted packages.
 */
namespace Mod::Loader
{
/// Bounds for numeric package versions. An empty bound is open.
struct FVersionRange
{
	/// Inclusive minimum, or empty to allow any lower version.
	FString Minimum;
	/// Exclusive maximum, or empty to allow any higher version.
	FString Before;

	/** @brief Tests a canonical major.minor.patch version against the range.
	 * @param Version Three decimal components of at most nine digits each.
	 * Only a component equal to zero may start with zero.
	 * @return True when the version parses and satisfies both bounds.
	 */
	MODLOADER_API bool Contains(const FString& Version) const;
};

/// A package dependency resolved before extension registration.
struct FModDependency
{
	/// Canonical lowercase GUID digits of the dependency.
	FString ModId;
	/// Accepted versions of the dependency.
	FVersionRange Versions;
	/// Whether resolution requires a compatible dependency.
	bool bRequired = true;
};

/// An exported service a mod declares that it will consume.
struct FServiceDependency
{
	/// Service ID published by the provider.
	FName Id;
	/// Provider GUID as lowercase digits.
	FString Provider;
	/// Published API type required by the consumer.
	FName TypeId;
	/// Lowercase hexadecimal fingerprint of the generated signature.
	FString Signature;
	/// Accepted versions of the service.
	FVersionRange Versions;
	/// Whether resolution requires a compatible service provider.
	bool bRequired = true;
	/// A session binding survives World changes within the same GameInstance.
	bool bGameInstance = false;
	/// Imported declaration data, interpreted by ModEnv before executing any Mod.
	TSharedPtr<const FJsonObject> Interface;
};

/// A service advertised before the package contributes any executable code.
struct FServiceOffer
{
	/// ID this package advertises to consumers.
	FName Id;
	/// Published API type of the service provider.
	FName TypeId;
	/// Lowercase hexadecimal fingerprint of the generated signature.
	FString Signature;
	/// Canonical major.minor.patch version exposed to consumers.
	FString Version;
	/// Additional capability a consumer must hold, when specified.
	FName Permission;
	/// ID of the Actor-spawning Patch that supplies this service, if any.
	FName Patch;
	/// A session service has no dependency on World objects.
	bool bGameInstance = false;
	/// Concrete implementation within this package. Empty for a host object.
	FString ClassId;
	/** @brief Contract data for a service implemented by the executor. No code
	 * is loaded from this field.
	 */
	TSharedPtr<const FJsonObject> Interface;
};

/// The operations supported by a game-defined content slot.
enum class EContentAction : uint8
{
	/// Adds a logical content ID.
	Provide,
	/// Offers a replacement asset.
	Replace,
	/// Explicitly disables the ID.
	Disable,
};

/// A candidate for one logical content ID.
struct FContentCandidate
{
	/// Game-defined slot authorizing the candidate.
	FName Slot;
	/// Logical content ID within the slot.
	FName Id;
	/// Action offered for this ID.
	EContentAction Action = EContentAction::Provide;
	/// Cooked object under the declaring package root, empty for Disable.
	FSoftObjectPath Asset;
	/// Higher values take precedence when the host has no explicit choice.
	int32 Priority = 0;
};

/// The effects supported at a game-defined World anchor.
enum class EWorldPatchOperation : uint8
{
	/// Creates an Actor owned by the Patch.
	SpawnActor,
	/// Creates a scene component on the anchor's approved attachment.
	AttachComponent,
	/// Registers a cooked data asset with the host.
	RegisterData,
};

/// One cooked effect and its dependencies at a game-owned anchor.
struct FWorldPatch
{
	/// Identifier unique within this package.
	FName Id;
	/// Game-owned anchor at which the effect is requested.
	FName Anchor;
	/// Optional exclusivity key shared by competing effects at an anchor.
	FName ConflictKey;
	/// Type of effect requested.
	EWorldPatchOperation Operation = EWorldPatchOperation::SpawnActor;
	/// Cooked Actor class for a spawn.
	FSoftClassPath ActorClass;
	/// Cooked scene component class for an attachment.
	FSoftClassPath ComponentClass;
	/// Stable data key within this anchor.
	FName DataId;
	/// Cooked data asset for a registration.
	FSoftObjectPath DataAsset;
	/// Other Patch IDs in this package that must be applied first.
	TArray<FName> After;
	/// Named, declared services that must be available before this Patch.
	TArray<FName> RequiresServices;
	/// Seconds an optional Patch may wait for an anchor, zero for no wait.
	float WaitSeconds = 0;
	/// Whether an unavailable effect blocks World preparation.
	bool bRequired = true;
};

/// Pins a required Hook or Event to its generated signature.
struct FExtensionDependency
{
	/// Published Hook or Event ID, including its channel prefix.
	FName Id;
	/// Required lowercase hexadecimal signature fingerprint.
	FString Signature;
};

/// Verified declarations from the versioned package extension section.
struct FPackageExtensions
{
	/// Package dependencies considered when resolving the selected Mod set.
	TArray<FModDependency> Mods;
	/// Service bindings requested from other Mods.
	TArray<FServiceDependency> Services;
	/// Service contracts offered to other Mods.
	TArray<FServiceOffer> Provides;
	/// Canonical GUIDs the package forbids in the same selection.
	TArray<FString> IncompatibleMods;
	/// Grants the package requires in the selected World plan.
	TSet<FName> RequiredGrants;
	/// Published Hook and Event signatures the package expects.
	TArray<FExtensionDependency> Contracts;
	/// Candidate changes to content resolved by the host.
	TArray<FContentCandidate> Content;
	/// Effects to apply at authorized World anchors.
	TArray<FWorldPatch> Patches;
	/** @brief GUID declarations use schema 3.
	 * Zero means absent.
	 */
	int32 SchemaVersion = 0;
	/// Whether the package has an explicit extensions section.
	bool bDeclared = false;
};
} // namespace Mod::Loader
