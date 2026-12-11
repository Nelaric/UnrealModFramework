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
#include "Misc/Optional.h"
#include "ModPackageExtensions.h"
#include "Templates/SharedPointer.h"
#include "Modules/ModuleInterface.h"
#include "UObject/NameTypes.h"

namespace Mod::Loader
{
struct FNativeCode;

/// Identifies the entry point that finished a load.
enum class ELoadOrigin : uint8
{
	/// The configured scan at game or PIE startup.
	Startup,
	/// An explicit LoadPackage or LoadDirectory call.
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
	/// Exact archive selections, keyed by lowercase Mod ID.
	TMap<FString, FString> Archives;
};

/// Shared release identity assigned by the host to specific archive bytes.
struct FGameplayRelease
{
	/// Stable ID shared by compatible target artifacts.
	FString ReleaseId;
	/// SHA-256 of their shared gameplay contract.
	FString CompatibilityDigest;
};

/// Admission and trust settings supplied by the game.
struct FLoadPolicy
{
	/// Exact SHA-256 values of complete packages approved by the host.
	TArray<FString> TrustedPackageSha256;
	/// Time budget in seconds for archive and cache preparation.
	float PreparationTimeoutSeconds = 120.0f;
	/// Overrides the default of enforcing only a populated allowlist.
	TOptional<bool> bEnforcePackageAllowlist;
	/// Selection for this load and its directory watcher.
	FPackageSelection Selection;
	/// Per-Mod grant limits. An empty map allows published capabilities.
	TMap<FString, TSet<FName>> Grants;
	/// Host-published gameplay release identities keyed by archive SHA-256.
	TMap<FString, FGameplayRelease> GameplayReleases;
};

/// Content described by a mounted mod package.
struct FMountedPackage
{
	/// Lowercase mod identifier.
	FString ModId;
	/// Published mod version.
	FString Version;
	/// The package namespace fixed at cook time.
	FString PackageRoot;
	/// SHA-256 of the complete archive.
	FString ArchiveSha256;
	/// Sorted cooked package names in this namespace.
	TArray<FName> PackageNames;
	/// Cooked Blueprint class paths for the mod's session entry points.
	TArray<FString> LifecycleClasses;
	/// Verified extension requirements and content declarations.
	FPackageExtensions Extensions;
	/// Capabilities granted by the policy that admitted this archive.
	TSet<FName> GrantedCapabilities;
	/// Shared release identity, defaulting to the exact archive digest.
	FGameplayRelease GameplayRelease;
	/// Whether the admission policy requires this package to be present.
	bool bRequiredByHost = false;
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
	/// True when this exact archive was already mounted.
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

	/** @brief Mounts eligible .mod files directly inside a directory.
	 * @param Directory Directory on the physical filesystem.
	 * @param Policy Trusted release policy for the current game.
	 * @return A result per candidate, an empty list, or a scan-level error.
	 * @details Call on the Game Thread. Different archives with the same
	 * Mod ID in one scan are rejected before that ID is mounted.
	 */
	virtual TArray<FLoadResult> LoadDirectory(const FString& Directory, const FLoadPolicy& Policy) = 0;

	/** @brief Copies mounted packages that can be activated.
	 * @return A snapshot sorted by mod ID.
	 * @pre Call on the Game Thread.
	 */
	virtual TArray<FMountedPackage> GetMountedPackages() const = 0;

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
	/// Records the load completed selected for the mod loader module.
	FOnLoadCompleted LoadCompleted;
	/// Records the before unload selected for the mod loader module.
	FOnBeforeUnload BeforeUnload;
	/// Records the extension validator selected for the mod loader module.
	FValidateExtensions ExtensionValidator;
};
} // namespace Mod::Loader
