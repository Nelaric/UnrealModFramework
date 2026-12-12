// Copyright (c) 2026 Nelaric Contributors
/** @file ModLoader.h
 * @brief Defines the loader's results and package entry points.
 * @details Part of the ModLoader module.
 */
#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Misc/Guid.h"
#include "Misc/Optional.h"
#include "ModPackageExtensions.h"
#include "Templates/SharedPointer.h"
#include "Modules/ModuleInterface.h"
#include "UObject/NameTypes.h"

/** @brief Runtime package selection, mounting and lifecycle notifications on
 * the Game Thread.
 */
namespace Mod::Loader
{
struct FNativeCode;

/// Identifies the entry point that finished a load.
enum class ELoadOrigin : uint8
{
	/// The configured scan at game or PIE startup.
	Startup,
	/// An explicit single-package, package-set or directory load.
	Manual,
	/// A package found by the mod directory watch.
	DirectoryWatch,
};

/// Stable results for package preparation and mounting.
enum class ELoadError : uint8
{
	/// Content is mounted.
	None,
	/// The call did not run on the game thread.
	WrongThread,
	/// A load is already in progress.
	Busy,
	/// The host release policy is incomplete or invalid.
	InvalidPolicy,
	/// The installed package directory or archive could not be read.
	InputUnavailable,
	/// The archive, manifest, or index is malformed or unsupported.
	InvalidArchive,
	/// The package does not match the host release or supported features.
	Incompatible,
	/// The host allowlist or required grants rejected the archive.
	Untrusted,
	/// The package set exceeds a loader limit.
	LimitExceeded,
	/// The preparation time budget was exhausted.
	TimedOut,
	/// A payload does not match its declared digest.
	IntegrityFailure,
	/// The verified cache could not be prepared.
	CacheFailure,
	/// A mod identity, package root, or container collides.
	Conflict,
	/// The host does not expose the required container backend.
	BackendUnavailable,
	/// Native container metadata is invalid or outside the mod namespace.
	InvalidContainer,
	/// The engine could not make the contents available.
	MountFailed,
	/// Engine mount state requires a process restart.
	RestartRequired,
	/// This candidate was excluded by the host's package selection.
	NotSelected,
	/// The host could not prepare the selected dependency graph.
	PlanRejected,
};

/// Host selection applied before mounting or freezing a session.
struct FPackageSelection
{
	/// An unset filter enables all eligible candidates.
	TOptional<TSet<FString>> Enabled;
	/// Packages whose absence blocks preparation.
	TSet<FString> Required;
	/** @brief Exact versions keyed by 32 lowercase GUID digits. Legacy IDs
	 * retain SHA-256 pins.
	 */
	TMap<FString, FString> Archives;
	/** @brief Lower ranks come first among dependency-ready candidates. Unranked
	 * ties use the stable ID.
	 */
	TMap<FString, int32> PreferredOrder;
};

/// Shared gameplay identity across compatible targets for a release.
struct FGameplayRelease
{
	/// Stable ID shared by compatible target artifacts.
	FString ReleaseId;
	/// Stable GUID and version for v6, or the legacy gameplay contract digest.
	FString CompatibilityDigest;
};

/// Admission and trust settings supplied by the game.
struct FLoadPolicy
{
	/// Exact SHA-256 values of legacy packages approved by the host.
	TArray<FString> TrustedPackageSha256;
	/// Time budget in seconds for archive and cache preparation.
	float PreparationTimeoutSeconds = 120.0f;
	/// Overrides the default of enforcing only a populated allowlist.
	TOptional<bool> bEnforcePackageAllowlist;
	/// Selection for this load and its directory watcher.
	FPackageSelection Selection;
	/// Per-Mod grant limits. An empty map allows published capabilities.
	TMap<FString, TSet<FName>> Grants;
	/// Host-published legacy gameplay release identities keyed by archive SHA-256.
	TMap<FString, FGameplayRelease> GameplayReleases;
};

/// Content described by a mounted mod package.
struct FMountedPackage
{
	/// The 32 lowercase digits of Guid, or the original lowercase ID for v5.
	FString ModId;
	/// Published mod version.
	FString Version;
	/// The package namespace fixed at cook time.
	FString PackageRoot;
	/// SHA-256 of the complete v5 archive. Empty for v6.
	FString ArchiveSha256;
	/// Sorted cooked package names in this namespace.
	TArray<FName> PackageNames;
	/// Cooked Blueprint class paths for the mod's session entry points.
	TArray<FString> LifecycleClasses;
	/// Verified extension requirements and content declarations.
	FPackageExtensions Extensions;
	/// Capabilities granted by the policy that admitted this archive.
	TSet<FName> GrantedCapabilities;
	/** @brief Stable GUID and version for v6, or the host release or archive
	 * digest for v5.
	 */
	FGameplayRelease GameplayRelease;
	/// Whether the admission policy requires this package to be present.
	bool bRequiredByHost = false;
	/// Tie-break rank retained for a default GameInstance session.
	int32 LoadRank = MAX_int32;
	/** @brief Whether this mod supplies an independent extension entry point.
	 * @return True when the native code is valid.
	 */
	bool HasNativeExtension() const
	{
		return NativeCode.IsValid();
	}

	/// Opaque content prepared by the loader for FNativeLibrary.
	TSharedPtr<const FNativeCode, ESPMode::ThreadSafe> NativeCode;
	/// Whether the admission policy permits published capabilities by default.
	bool bUsePublishedCapabilities = false;
	/// Package identity read from v6. Invalid for v5.
	FGuid Guid;
	/// Author project name for display only. It never participates in selection.
	FString DisplayName;
	/// Manifest declaration, available before native code has been prepared.
	bool bDeclaresNative = false;

	/** @brief Returns the exact pin value within this Mod ID.
	 * @assumes Archive preparation has set the identity and revision.
	 * @return The published version for v6 or the v5 archive digest.
	 */
	const FString& GetRevision() const
	{
		return Guid.IsValid() ? Version : ArchiveSha256;
	}

	/** @brief Applies the host's enabled set and exact pin to this candidate.
	 * @param Selection Host filters keyed by canonical Mod ID.
	 * @return True if neither filter excludes this revision.
	 */
	bool MatchesSelection(const FPackageSelection& Selection) const
	{
		const FString* Pin = Selection.Archives.Find(ModId);
		return (!Selection.Enabled || Selection.Enabled->Contains(ModId)) &&
		       (!Pin || GetRevision().Equals(*Pin, ESearchCase::IgnoreCase));
	}

	/** @brief Compares two prepared packages for duplicate admission.
	 * @param Other Candidate or mounted package to compare.
	 * @return True for the same GUID and version or the same legacy ID and
	 * digest.
	 */
	bool IsSameRevision(const FMountedPackage& Other) const
	{
		return Guid == Other.Guid && ModId == Other.ModId && GetRevision() == Other.GetRevision();
	}
};

/** @brief Resolves a package set in dependency order.
 * @param Candidates Verified package records in arbitrary order.
 * @param Selection Host filters, requirements and exact pins.
 * @param OutOrder Indices into Candidates in dependency order on success.
 * @param OutError Conflict or dependency details when resolution fails.
 * @return Whether the entire selected plan is consistent.
 */
MODLOADER_API bool ResolvePackageOrder(TConstArrayView<const FMountedPackage*> Candidates,
                                       const FPackageSelection& Selection, TArray<int32>& OutOrder, FString& OutError);

/** @brief Hashes canonical UTF-8 plan data with SHA-256.
 * @param CanonicalPlan Canonical plan supplied for the current operation.
 * @return Text result for hash package plan.
 */
MODLOADER_API FString HashPackagePlan(const FString& CanonicalPlan);

/// Keeps extension admission fixed while a GameInstance has a live session.
struct FPackageSessionLease
{
};

/// Outcome for one input path, including its mounted content on success.
struct FLoadResult
{
	/// Archive path, or the directory for a scan-level failure.
	FString Path;
	/// Machine-readable failure category.
	ELoadError Error = ELoadError::None;
	/// Explanation for logs or user interfaces.
	FString Detail;
	/// Mounted content for a successful operation.
	FMountedPackage Package;
	/// True when this package revision was already mounted.
	bool bAlreadyMounted = false;

	/** @brief Whether the requested content is available to the package loader.
	 * @return True when error is none.
	 */
	bool IsSuccess() const
	{
		return Error == ELoadError::None;
	}
};

/** @brief Loads approved cooked content for a game or PIE session.
 * @details Loading performs synchronous I/O and engine mounts. Use a
 * Game Thread startup gate. Removing a watched source begins unload.
 * Active leases and engine references can delay the release of mounts.
 */
class MODLOADER_API IModLoaderModule : public IModuleInterface
{
public:
	/** @brief Supplies explicit startup paths and may amend the host policy
	 * before admission.
	 */
	DECLARE_DELEGATE_TwoParams(FStartupPackageSource, TArray<FString>&, FLoadPolicy&);

	/// Receives the origin, input path, and results of a finished load.
	DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnLoadCompleted, ELoadOrigin, const FString&, TConstArrayView<FLoadResult>);

	/// Receives a mounted package while its content is still available.
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnBeforeUnload, const FMountedPackage&);

	/** @brief Returns the service owned by the enabled ModLoader module.
	 * @return The module-owned service, valid until module shutdown.
	 */
	static IModLoaderModule& Get();

	/** @brief Verifies and mounts one archive on the game thread.
	 * @param Path Path to the .mod file on the physical filesystem.
	 * @param Policy Trusted release policy for the current game.
	 * @return Mounted content or a diagnostic for a rejected input.
	 * @details The call emits a completion event, including on failure.
	 */
	virtual FLoadResult LoadPackage(const FString& Path, const FLoadPolicy& Policy) = 0;

	/** @brief Resolves explicit archive paths together and mounts them in
	 * dependency order.
	 * @param Paths Physical .mod paths. An empty list still checks required
	 * selections.
	 * @param Policy Host policy shared by all inputs and the resulting plan.
	 * @validation Applies the same session, policy, preparation and mount
	 * checks as a directory load.
	 * @return Results in input order, a set-level failure, or an additional
	 * plan diagnostic.
	 * @sideeffects Publishes one manual completion with an empty source path.
	 */
	virtual TArray<FLoadResult> LoadPackageSet(const TArray<FString>& Paths, const FLoadPolicy& Policy) = 0;

	/** @brief Withdraws a mounted package from new users and requests safe
	 * release.
	 * @param ModId GUID in digits or hyphenated form, or a legacy Mod ID.
	 * @param Error Receives the reason for rejection or synchronous release
	 * failure.
	 * @return True if released or queued behind live leases. Deferred release
	 * failures are logged.
	 * @validation Rejects unsafe session transitions and missing packages on
	 * the Game Thread.
	 * @sideeffects Notifies listeners before engine release. A failed release
	 * retains its mount.
	 */
	virtual bool RequestUnload(const FString& ModId, FString& Error) = 0;

	/** @brief Mounts eligible .mod files directly inside a directory.
	 * @param Directory Directory on the physical filesystem.
	 * @param Policy Trusted release policy for the current game.
	 * @return A result per candidate, an empty list, or a scan-level error.
	 * @details Call on the Game Thread. Conflicting revisions of a selected
	 * Mod ID are rejected before that ID is mounted.
	 */
	virtual TArray<FLoadResult> LoadDirectory(const FString& Directory, const FLoadPolicy& Policy) = 0;

	/** @brief Copies mounted packages that can be activated.
	 * @return A snapshot sorted by mod ID.
	 * @pre Call on the Game Thread.
	 */
	virtual TArray<FMountedPackage> GetMountedPackages() const = 0;

	/** @brief Gets the startup source invoked once per game or PIE startup.
	 * @pre Bind on the Game Thread before startup and unbind before the
	 * provider shuts down.
	 * @return The module-owned delegate. Its paths and policy are borrowed for
	 * the call.
	 * @sideeffects A bound source replaces local scanning and watching even for
	 * an empty set.
	 */
	FStartupPackageSource& StartupPackageSource()
	{
		return StartupSource;
	}

	/** @brief Gets the startup, manual load and directory-watch event.
	 * @return The module-owned delegate.
	 * @details One broadcast per operation. Wrong-thread and reentrant
	 * completions defer delivery. Callback references expire on return.
	 * @pre Add and remove listeners on the Game Thread.
	 */
	FOnLoadCompleted& OnLoadCompleted()
	{
		return LoadCompleted;
	}

	/** @brief Gets the game-thread event for a package beginning unload.
	 * @return The module-owned delegate. The package reference is
	 * borrowed for the duration of the callback.
	 */
	FOnBeforeUnload& OnBeforeUnload()
	{
		return BeforeUnload;
	}

public:
	/** @brief Reads the host gameplay identity used in network admission.
	 * @param OutRelease Receives the release identity on success.
	 * @return True when the host publishes a valid release identity.
	 */
	static bool ReadGameplayRelease(FGameplayRelease& OutRelease);
	/** @brief Pins a mounted package to delay its release.
	 * @pre Call on the Game Thread.
	 * @param ModId Canonical identity of the package to pin.
	 * @return A lease, or empty if absent, removed or unloading.
	 */
	virtual TSharedPtr<const FMountedPackage> PinMountedPackage(const FString& ModId) = 0;
	/** @brief Copies the most recent startup scan results on the Game Thread.
	 * @return The startup results selected for Mod loading and mounting.
	 */
	virtual TArray<FLoadResult> GetStartupResults() const = 0;
	/** @brief Reports startup scan readiness on the Game Thread.
	 * @return Whether the scan finished, including with an empty selection.
	 */
	virtual bool HasCompletedStartup() const = 0;
	/** @brief Pins the selected package session on the Game Thread.
	 * @return An owning reference to the current package session lease.
	 */
	virtual TSharedRef<const FPackageSessionLease> PinPackageSession() = 0;
	/** @brief Whether the loader is blocked pending restart. Use on Game Thread.
	 * @return True when the restart required condition holds.
	 */
	virtual bool IsRestartRequired() const = 0;
	/** @brief Blocks future loads on the Game Thread and records the first cause.
	 * @param Reason Reason supplied for the current operation.
	 */
	virtual void RequireRestart(const FString& Reason) = 0;
	/// Validates a package's extensions and returns a diagnostic on rejection.
	DECLARE_DELEGATE_RetVal_TwoParams(bool, FValidateExtensions, const FMountedPackage&, FString&);
	/** @brief Gets the framework's validation hook for package extensions.
	 * @return Reference to the validate extensions.
	 */
	FValidateExtensions& ValidateExtensions()
	{
		return ExtensionValidator;
	}

protected:
	/** @brief Notifies listeners of the outcome of a package mount attempt.
	 * @param Origin Origin supplied for the current operation.
	 * @param Path Filesystem path supplied as path for the mod loader module.
	 * @param Results Results supplied for the current operation.
	 */
	void BroadcastLoadCompleted(ELoadOrigin Origin, const FString& Path, TConstArrayView<FLoadResult> Results)
	{
		LoadCompleted.Broadcast(Origin, Path, Results);
	}

	/** @brief Notifies listeners while the mounted package is still available.
	 * @param Package Package supplied for the current operation.
	 */
	void BroadcastBeforeUnload(const FMountedPackage& Package)
	{
		BeforeUnload.Broadcast(Package);
	}

private:
	/// Single owner of startup selection, if supplied by the host.
	FStartupPackageSource StartupSource;
	/// Records the load completed selected for the mod loader module.
	FOnLoadCompleted LoadCompleted;
	/// Records the before unload selected for the mod loader module.
	FOnBeforeUnload BeforeUnload;
	/// Records the extension validator selected for the mod loader module.
	FValidateExtensions ExtensionValidator;
};
} // namespace Mod::Loader
