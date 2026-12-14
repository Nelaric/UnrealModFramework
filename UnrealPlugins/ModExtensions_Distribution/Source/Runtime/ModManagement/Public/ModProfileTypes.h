// Copyright (c) 2026 Nelaric Contributors
/** @file ModProfileTypes.h
 * @brief Defines ModManagement profile choices and runtime snapshots.
 */
#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Misc/Guid.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"

#include "ModProfileTypes.generated.h"

/// Outcome of a management operation, independent of its diagnostic text.
UENUM(BlueprintType)
enum class EModManagementStatus : uint8
{
	/// The requested operation completed.
	Success,
	/// The selection is saved but the live session cannot adopt it yet.
	PendingRestart,
	/// The game disabled this operation.
	Disabled,
	/// The argument or serialized document is invalid.
	InvalidInput,
	/// The requested installation, version or profile was not found.
	NotFound,
	/// A profile name or version lock prevents the requested change.
	Conflict,
	/// Dependencies, host requirements or conflicts prevent activation.
	InvalidPlan,
	/// The profile store or the installation could not be updated.
	StorageError,
	/// A live load or session transition failed after selection.
	RuntimeError,
	/// A change is in progress or this subsystem is shutting down.
	Busy
};

/// A copied result suitable for both Blueprint and native callers.
USTRUCT(BlueprintType)
struct MODMANAGEMENT_API FModManagementResult
{
	GENERATED_BODY()

	/// Stable outcome. PendingRestart also indicates an accepted change.
	UPROPERTY(BlueprintReadOnly, Category = "Mods")
	EModManagementStatus Status = EModManagementStatus::Success;

	/// Diagnostic for the operation, empty on success.
	UPROPERTY(BlueprintReadOnly, Category = "Mods")
	FString Message;
};

/// Explicit preference for one GUID, independent of installation source.
USTRUCT(BlueprintType)
struct MODMANAGEMENT_API FModProfileEntry
{
	GENERATED_BODY()

	/// Identity shared by all installed versions.
	UPROPERTY(BlueprintReadOnly, Category = "Mods")
	FGuid Guid;

	/// Whether the profile requests this mod.
	UPROPERTY(BlueprintReadOnly, Category = "Mods")
	bool bEnabled = true;

	/// Empty selects the latest compatible version.
	UPROPERTY(BlueprintReadOnly, Category = "Mods")
	FString PinnedVersion;

	/** @brief Tie-break rank among packages with no pending dependencies.
	 * INDEX_NONE restores GUID order.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Mods")
	int32 Order = INDEX_NONE;

	/// Optional game-defined settings, kept separate for each profile.
	UPROPERTY(BlueprintReadOnly, Category = "Mods")
	FString Settings;
};

/// Portable profile. The default profile follows discovery by default.
USTRUCT(BlueprintType)
struct MODMANAGEMENT_API FModProfile
{
	GENERATED_BODY()

	/// Unique case-insensitive label, never used as a filesystem path.
	UPROPERTY(BlueprintReadOnly, Category = "Mods")
	FString Name;

	/// Selection for GUIDs with no explicit preference.
	UPROPERTY(BlueprintReadOnly, Category = "Mods")
	bool bEnableByDefault = false;

	/// At most one override per GUID.
	UPROPERTY(BlueprintReadOnly, Category = "Mods")
	TArray<FModProfileEntry> Mods;
};

/// Exact portable pack requirement with optional acquisition hints.
USTRUCT(BlueprintType)
struct MODMANAGEMENT_API FModPackItem
{
	GENERATED_BODY()

	/// Only the GUID identifies the requested mod.
	UPROPERTY(BlueprintReadOnly, Category = "Mods")
	FGuid Guid;

	/// Required published package version.
	UPROPERTY(BlueprintReadOnly, Category = "Mods")
	FString Version;

	/// Optional distribution instance supplied by the exporting game.
	UPROPERTY(BlueprintReadOnly, Category = "Mods")
	FName Provider;

	/// Opaque provider item ID, never interpreted as a local path.
	UPROPERTY(BlueprintReadOnly, Category = "Mods")
	FString ItemId;
};

/// Desired and live state for a single GUID at the time of the query.
USTRUCT(BlueprintType)
struct MODMANAGEMENT_API FModRuntimeState
{
	GENERATED_BODY()

	/// GUID supplied to the query.
	UPROPERTY(BlueprintReadOnly, Category = "Mods")
	FGuid Guid;

	/// Whether discovery currently lists any version.
	UPROPERTY(BlueprintReadOnly, Category = "Mods")
	bool bInstalled = false;

	/// Selection requested by the active profile before graph resolution.
	UPROPERTY(BlueprintReadOnly, Category = "Mods")
	bool bEnabled = false;

	/// Exact profile lock, including one on a disabled mod.
	UPROPERTY(BlueprintReadOnly, Category = "Mods")
	FString PinnedVersion;

	/// Empty when the mod is excluded or the plan is invalid.
	UPROPERTY(BlueprintReadOnly, Category = "Mods")
	FString SelectedVersion;

	/// Empty when no version is available from the live loader.
	UPROPERTY(BlueprintReadOnly, Category = "Mods")
	FString LoadedVersion;

	/// Whether adopting this change depends on a new session or restart.
	UPROPERTY(BlueprintReadOnly, Category = "Mods")
	bool bPendingRestart = false;
};
