// Copyright (c) 2026 Nelaric Contributors
/** @file ModLoader.h
 * @brief Defines the loader's results and package entry points.
 * @details Part of the ModLoader module.
 */
#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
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

class FArchive;

/** @brief Runtime package selection, mounting and lifecycle notifications on
 * the Game Thread.
 */
namespace Mod::Loader
{
/// Identifies the entry point that finished a load.
enum class ELoadOrigin : uint8
{
	/// The configured scan at game or PIE startup.
	Startup,
	/// An explicit single-package, package-set or directory load.
	Manual,
	/// A package found by the mod directory watch.
	DirectoryWatch,
	/// The profile coordinator reacting to an inventory change.
	Profile,
};

/** @brief Game-thread snapshot of one admitted batch of portable Mods.
 * @details Counts include cache hits. No pending work is reported after a
 * terminal result, including a failed build.
 */
struct FContentPreparationProgress
{
	/// Operation awaiting materialization. Ignore when idle.
	ELoadOrigin Origin = ELoadOrigin::Manual;
	/// Portable archives already built or restored from cache.
	int32 Completed = 0;
	/// Number of selected portable archives, or zero when idle.
	int32 Total = 0;

	/** @brief Reports whether the batch still awaits a game-thread decision.
	 * @return True through the final validation and mount, even at 100 percent.
	 */
	bool IsPending() const
	{
		return Total > 0;
	}

	/** @brief Reports whether a session must wait for its selected packages.
	 * @return True while startup or a profile change is awaiting its mounts.
	 */
	bool IsSessionPending() const
	{
		return IsPending() && (Origin == ELoadOrigin::Startup || Origin == ELoadOrigin::Profile);
	}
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
	/** @brief Version or exact SHA-256 selections keyed by lowercase GUID digits.
	 */
	TMap<FString, FString> Archives;
	/** @brief Lower ranks come first among dependency-ready candidates. Unranked
	 * ties use the stable ID.
	 */
	TMap<FString, int32> PreferredOrder;
	/** @brief Archive hashes observed when the host selected local files.
	 * @details Reject replacements without granting trust or changing pins.
	 */
	TMap<FString, FString> ExpectedArchives;
};

/// Shared gameplay identity across compatible targets for a release.
struct FGameplayRelease
{
	/// Stable ID shared by compatible target artifacts.
	FString ReleaseId;
	/// Stable gameplay identity across per-platform builds.
	FString CompatibilityDigest;
};

/// Admission and trust settings supplied by the game.
struct FLoadPolicy
{
	/** @brief Exact SHA-256 values approved by the host.
	 * @details UE assets need approval here or an exact host archive pin
	 * before materialization, container inspection and mounting.
	 */
	TArray<FString> TrustedPackageSha256;
	/// Time budget in seconds for archive and cache preparation.
	float PreparationTimeoutSeconds = 120.0f;
	/// General allowlist override. UE assets still need an approved digest.
	TOptional<bool> bEnforcePackageAllowlist;
	/// Selection for this load and its directory watcher.
	FPackageSelection Selection;
	/// Per-Mod grant limits. An empty map allows published capabilities.
	TMap<FString, TSet<FName>> Grants;
	/// Host-published gameplay release identities keyed by archive SHA-256.
	TMap<FString, FGameplayRelease> GameplayReleases;
};

/** @brief One automatic callback requested by an implementation.
 * @details The host verifies the published contract at binding.
 */
struct FModCallbackDesc
{
	/// Stable channel or lifecycle operation from the SDK.
	FString OperationId;
	/// Published signature identity for this operation.
	FString SignatureId;
	/// Stage as declared by the SDK, independent of registration priority.
	FString Stage;
};

/** @brief Owned description of one concrete SDK subclass.
 * @details ClassId is unique within this Mod across both executors.
 */
struct FModImplementation
{
	/// Stable implementation identity, never the identity of its parent.
	FString ClassId;
	/// Published SDK type immediately extended by the implementation.
	FString ParentTypeId;
	/// GameInstance or World.
	FString Scope;
	/// Wasm or Blueprint.
	FString ExecutorKind;
	/// Module-local creation entry or canonical Blueprint generated class path.
	FString Entry;
	/// Automatic registrations in declaration order, excluding manual ones.
	TArray<FModCallbackDesc> Callbacks;
};

/// Content described by a mounted mod package.
struct FMountedPackage
{
	/// Canonical lowercase GUID digits.
	FString ModId;
	/// Published mod version.
	FString Version;
	/// The GUID namespace preserved through preparation and mounting.
	FString PackageRoot;
	/// SHA-256 of this complete archive, independent of the published version.
	FString ArchiveSha256;
	/// Sorted cooked package names in this namespace.
	TArray<FName> PackageNames;
	/// Immutable views kept alive by PinMountedPackage.
	TArray<FModImplementation> Implementations;
	/// ABI checked by ModWASM during admission. Zero without a program.
	uint32 WasmAbiVersion = 0;
	/// Declared import namespace for the execution backend.
	FString WasmImportModule;
	/// Verified WASM bytes, if present. Borrow only while leased.
	TArray<uint8> WasmCode;
	/// Verified extension requirements and content declarations.
	FPackageExtensions Extensions;
	/// Capabilities granted by the policy that admitted this archive.
	TSet<FName> GrantedCapabilities;
	/** @brief Stable identity across target-specific files of the same release.
	 */
	FGameplayRelease GameplayRelease;
	/// Whether the admission policy requires this package to be present.
	bool bRequiredByHost = false;
	/// Whether the admission policy permits published capabilities by default.
	bool bUsePublishedCapabilities = false;
	/// Persistent GUID shared by platform builds.
	FGuid Guid;
	/// Author project name for display only. It never participates in selection.
	FString DisplayName;
	/// Preferred order from the selected game profile.
	int32 LoadRank = MAX_int32;

	/** @brief Reports whether the package carries a WASM extension.
	 * @return True when archive admission retained a WASM program.
	 */
	bool HasWasmExtension() const
	{
		return !WasmCode.IsEmpty();
	}

	/** @brief Preserves the legacy host query for native code.
	 * @return False. The current loader never mounts native executables.
	 * @see HasWasmExtension
	 */
	bool HasNativeExtension() const
	{
		return false;
	}

	/** @brief Returns the exact pin value within this Mod ID.
	 * @assumes Archive preparation has set the identity and revision.
	 * @return The published version of this GUID.
	 */
	const FString& GetRevision() const
	{
		return Version;
	}

	/** @brief Applies the enabled set, pin and observed archive identity.
	 * @param Selection Host filters keyed by canonical Mod ID.
	 * @return True if all supplied filters accept this revision.
	 */
	bool MatchesSelection(const FPackageSelection& Selection) const
	{
		const FString* Pin = Selection.Archives.Find(ModId);
		const FString* Expected = Selection.ExpectedArchives.Find(ModId);
		return (!Selection.Enabled || Selection.Enabled->Contains(ModId)) &&
		       (!Pin || Version == *Pin || ArchiveSha256.Equals(*Pin, ESearchCase::IgnoreCase)) &&
		       (!Expected || (!ArchiveSha256.IsEmpty() && ArchiveSha256.Equals(*Expected, ESearchCase::IgnoreCase)));
	}

	/** @brief Compares two prepared packages for duplicate admission.
	 * @param Other Candidate or mounted package to compare.
	 * @return True only for the same identity, version and verified bytes.
	 */
	bool IsSameRevision(const FMountedPackage& Other) const
	{
		return Guid == Other.Guid && ModId == Other.ModId && GetRevision() == Other.GetRevision() &&
		       !ArchiveSha256.IsEmpty() && ArchiveSha256.Equals(Other.ArchiveSha256, ESearchCase::IgnoreCase);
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

/// Outcome for one input, including its mounted content on success.
struct FLoadResult
{
	/// Physical archive or scan directory. Empty for borrowed bytes or streams.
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

/** @brief Loads approved content for a game or PIE session.
 * @details Manual calls are synchronous. Startup, automatic profile loads
 * and watched sources can finish later while portable assets are built.
 * Wait for the startup result before starting a session. Removing a watched
 * source begins unload.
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

	/** @brief Verifies and mounts an in-memory Mod on the game thread.
	 * @param Data Complete archive bytes borrowed for this call.
	 * @param Policy Host policy applied as for a physical package.
	 * @pre Keep the storage valid and unchanged until return.
	 * @return Mounted content or a diagnostic for a rejected input.
	 * @details The result and the single completion event have an empty
	 * path. No bytes are borrowed after return.
	 */
	virtual FLoadResult LoadPackage(TConstArrayView<uint8> Data, const FLoadPolicy& Policy) = 0;

	/** @brief Verifies and mounts a seekable archive on the game thread.
	 * @param Archive Borrowed range from the initial Tell() to TotalSize().
	 * @param Policy Host policy applied as for a physical package.
	 * @pre Keep the bytes stable and grant exclusive access until return.
	 * @return Mounted content or a diagnostic for a rejected input.
	 * @details The loader attempts to restore the original position before
	 * mounting or reporting completion. The result and single completion
	 * have an empty path. The loader keeps no reference to Archive.
	 * @failure A read or restoration error prevents mounting. The loader
	 * preserves archive error flags.
	 */
	virtual FLoadResult LoadPackage(FArchive& Archive, const FLoadPolicy& Policy) = 0;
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

	/** @brief Applies an automatically selected profile on the game thread.
	 * @param Paths Physical archive names in the selected plan.
	 * @param Policy Narrowed host policy for this exact selection.
	 * @param Results Terminal outcomes when the operation was synchronous.
	 * @pre Only the active profile coordinator starts a profile operation.
	 * @return True if a future Profile completion will deliver the results.
	 * @details Loaders without asynchronous support use LoadPackageSet.
	 */
	virtual bool BeginProfileLoad(const TArray<FString>& Paths, const FLoadPolicy& Policy, TArray<FLoadResult>& Results)
	{
		Results = LoadPackageSet(Paths, Policy);
		return false;
	}

	/** @brief Withdraws a pending automatic profile load without a callback.
	 * @pre Only the profile coordinator calls this during teardown.
	 */
	virtual void CancelProfileLoad()
	{
	}

	/** @brief Withdraws a mounted package from new users and requests safe
	 * release.
	 * @param ModId GUID in digits or hyphenated form.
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
	/** @brief Samples the current portable asset preparation on the game thread.
	 * @return An idle snapshot for loaders without asynchronous preparation.
	 * @details Wait for OnLoadCompleted before consuming the selected batch.
	 */
	virtual FContentPreparationProgress GetContentPreparationProgress() const
	{
		return {};
	}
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
	 * @param Path Physical source path, empty for borrowed input.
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
