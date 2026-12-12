// Copyright (c) 2026 Nelaric Contributors
/** @file ModMultiplayerManifest.h
 * @brief Portable GUID requirements and game-facing differences for
 * ModManagement.
 * @details A manifest describes desired content. It cannot authorize a
 * source, supply a download location or replace the game's final network
 * and save admission checks.
 */
#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Misc/Guid.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"

#include "ModMultiplayerManifest.generated.h"

/// The side whose inventory the game wants to prepare or compare.
UENUM(BlueprintType)
enum class EModMultiplayerRole : uint8
{
	/// A joining player.
	Client,
	/// The authority hosting the session.
	Server
};

/** @brief Participation rules come from the expected manifest, never from
 * the inventory being compared.
 */
UENUM(BlueprintType)
enum class EModMultiplayerRequirement : uint8
{
	/// Required on both sides.
	Required,
	/// Differences are advisory. Acquisition requires an explicit opt-in.
	Optional,
	/// Required for clients and ignored by servers.
	ClientOnly,
	/// Required for servers and ignored by clients.
	ServerOnly
};

/** @brief One package identity, independent of provider, platform and
 * installation path.
 */
USTRUCT(BlueprintType)
struct MODMANAGEMENT_API FModMultiplayerEntry
{
	GENERATED_BODY()

	/// Unique, nonzero v6 identity.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mods")
	FGuid Guid;

	/** @brief Exact published version. Empty accepts any version for an unpinned
	 * requirement.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mods")
	FString Version;

	/// Which side needs this package.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mods")
	EModMultiplayerRequirement Requirement = EModMultiplayerRequirement::Required;

	/// Optional display text. Never used for identity or acquisition.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mods")
	FString DisplayName;
};

/** @brief Versioned input for a game-owned lobby, local server configuration
 * or save recovery.
 */
USTRUCT(BlueprintType)
struct MODMANAGEMENT_API FModMultiplayerManifest
{
	GENERATED_BODY()

	/// The only supported wire schema is 1.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mods")
	int32 SchemaVersion = 1;

	/// At most one requirement for each GUID.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mods")
	TArray<FModMultiplayerEntry> Mods;

	/** @brief Optional provider instance names that further restrict local
	 * download policy. Wire values remain strings until matched against locally
	 * enabled instances.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mods")
	TArray<FString> AllowedProviders;
};

/** @brief One actionable difference between expected packages and a mounted
 * or reported inventory.
 */
UENUM(BlueprintType)
enum class EModMultiplayerIssue : uint8
{
	/// No installed or reported version.
	Missing,
	/** @brief An installation or reported release exists, but the expected
	 * version is absent.
	 */
	VersionMismatch,
	/** @brief The requested release exists locally and still needs selection or
	 * activation.
	 */
	Inactive,
	/// The active profile protects a different release.
	VersionLocked,
	/// An existing session must end before the selected release can be used.
	PendingRestart,
	/** @brief A mounted or reported GUID is absent from the expected manifest.
	 * Informational only.
	 */
	Extra,
	/** @brief An existing save refers to an absent v5 package. Only the host can
	 * restore it.
	 */
	LegacyMissing
};

/** @brief One discrepancy. Local inventory fields are empty when comparing a
 * remote inventory.
 */
USTRUCT(BlueprintType)
struct MODMANAGEMENT_API FModMultiplayerDifference
{
	GENERATED_BODY()

	/** @brief Expected package, or the extra package. Legacy rows carry the
	 * original ID in DisplayName only.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Mods")
	FModMultiplayerEntry Mod;

	/// Reason the package appears in the report.
	UPROPERTY(BlueprintReadOnly, Category = "Mods")
	EModMultiplayerIssue Issue = EModMultiplayerIssue::Missing;

	/// Mounted or peer-reported version, empty when absent.
	UPROPERTY(BlueprintReadOnly, Category = "Mods")
	FString LoadedVersion;

	/// Local versions including disabled installations.
	UPROPERTY(BlueprintReadOnly, Category = "Mods")
	TArray<FString> InstalledVersions;

	/// Local profile lock, empty for automatic selection.
	UPROPERTY(BlueprintReadOnly, Category = "Mods")
	FString PinnedVersion;

	/// Whether this difference prevents the requested side from being ready.
	UPROPERTY(BlueprintReadOnly, Category = "Mods")
	bool bBlocking = false;

	/// True when local synchronization needs an acquisition before activation.
	UPROPERTY(BlueprintReadOnly, Category = "Mods")
	bool bNeedsDownload = false;
};

/** @brief A game-thread snapshot. Recheck after changes to the profile,
 * inventory or session.
 */
USTRUCT(BlueprintType)
struct MODMANAGEMENT_API FModMultiplayerReport
{
	GENERATED_BODY()

	/** @brief Validated target for this comparison. Save data and local paths
	 * are never embedded.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Mods")
	FModMultiplayerManifest Manifest;

	/** @brief Missing, mismatched, inactive and additional packages, including
	 * optional entries.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Mods")
	TArray<FModMultiplayerDifference> Differences;

	/** @brief Locally enabled sources permitted for direct acquisition, in
	 * preference order.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Mods")
	TArray<FName> Providers;

	/** @brief True when all blocking requirements match. The game must still run
	 * final admission.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Mods")
	bool bReady = false;

	/** @brief The host should defer travel or recovery and retry after the
	 * required restart.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Mods")
	bool bRestartRequired = false;

	/** @brief Validation, acquisition or activation diagnostic. Differences
	 * alone are not errors.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Mods")
	FString Error;
};
