// Copyright (c) 2026 Nelaric Contributors
/** @file ProfileRuntime.h
 * @brief Coordinates ModManagement changes with the shared game session.
 */
#pragma once

#include "ProfilePlan.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UModManagementSubsystem;

/// Serializes game-thread changes across GameInstances sharing one loader.
namespace Mod::Management::Profiles
{
/// Whether a durable change affects the running package set.
enum class EChange
{
	/// Save an inactive profile without touching the loader.
	SaveOnly,
	/// Validate the new active selection and try to apply it.
	Activate
};

/// Shared state owns snapshots and subscriptions. GameInstances own UI events.
struct FRuntime
{
	/// Original policy from ModLoader, before any profile restrictions.
	Loader::FLoadPolicy HostPolicy;

	/// Desired packages, distinct from the mounts currently in use.
	FPlan Desired;

	/// Last startup or activation attempt, including pending changes.
	FModManagementResult LastResult;

	/// IDs under management. Other manually loaded packages are left alone.
	TSet<FString> ManagedIds;

	/// Weak witnesses of queued unloads. The loader owns the actual leases.
	TMap<FString, TWeakPtr<const Loader::FMountedPackage>> Draining;

	/// True after the loader has supplied a startup policy.
	bool bHasPolicy = false;

	/// A stopped automatic session still needs to be opened after a retry.
	bool bSessionClosed = false;

	/** @brief Adds a GameInstance to the shared event stream.
	 * @param Owner Initialized subsystem to receive notifications.
	 */
	void Attach(UModManagementSubsystem& Owner);

	/** @brief Removes a GameInstance and releases unused subscriptions.
	 * @param Owner Subsystem entering shutdown.
	 */
	void Detach(UModManagementSubsystem& Owner);

	/** @brief Publishes preferences only after successful validation and I/O.
	 * @param Owner GameInstance requesting the change.
	 * @param Updated Editable snapshot of the new store.
	 * @param Change Whether to activate the selected profile.
	 * @return Rejection before commit or the live transition outcome.
	 */
	FModManagementResult Commit(UModManagementSubsystem& Owner, FStore&& Updated, EChange Change);

	/** @brief Resolves current inventory and retries deferred transitions.
	 * @param Owner Requesting GameInstance.
	 * @return Resolution or activation result.
	 */
	FModManagementResult Apply(UModManagementSubsystem& Owner);

	/** @brief Checks dependencies before releasing and removing a version.
	 * @param Owner Requesting GameInstance.
	 * @param Guid Installed GUID.
	 * @param Version Exact version to remove.
	 * @return Removal or transition outcome. Rechecks after storage errors.
	 */
	FModManagementResult Remove(UModManagementSubsystem& Owner, FGuid Guid, const FString& Version);

private:
	/// Weak recipients avoid retaining PIE instances between play sessions.
	TArray<TWeakObjectPtr<UModManagementSubsystem>> Instances;

	/// Single process-wide installation subscription.
	FDelegateHandle InventoryHandle;

	/// Startup completion subscription for early GameInstances.
	FDelegateHandle StartupHandle;

	/// Protects loader, persistence and event callbacks from nested edits.
	bool bChanging = false;

	/// Coalesces inventory notifications issued by an active transaction.
	bool bInventoryChanged = false;

	/** @brief Checks lifetime and rejects nested mutations.
	 * @param Owner Requesting subsystem.
	 * @return Whether a new transaction is allowed.
	 */
	bool CanEdit(const UModManagementSubsystem& Owner) const;

	/// Reconciles fresh inventory and broadcasts the updated snapshot.
	void InventoryChanged();

	/** @brief Records effective startup errors for all GameInstances.
	 * @param Origin Loader operation, ignored unless this is startup.
	 * @param Path Source directory supplied by the loader.
	 * @param Results Borrowed results valid until this callback returns.
	 */
	void Loaded(Loader::ELoadOrigin Origin, const FString& Path, TConstArrayView<Loader::FLoadResult> Results);

	/** @brief Updates the selected plan and requests a live transition.
	 * @param Owner Subsystem whose session may be drained.
	 * @param Plan Successfully validated desired selection.
	 * @return Runtime outcome after the desired selection is recorded.
	 */
	FModManagementResult Activate(UModManagementSubsystem& Owner, FPlan&& Plan);

	/** @brief Notifies attached instances after the operation settles.
	 * @param bProfiles Whether profile data was persisted.
	 * @param bActivation Whether a new activation result is available.
	 */
	void Notify(bool bProfiles, bool bActivation);
};

/** @brief Gets the process-wide profile coordinator.
 * @return Game-thread state valid for the module lifetime.
 */
FRuntime& Runtime();

/** @brief Resolves a profile using the original host policy.
 * @param Preferences Valid preference snapshot.
 * @param Installed Inventory to consider.
 * @param Plan Receives the resolved plan on success.
 * @return Storage or resolution outcome.
 */
FModManagementResult ResolveActive(const FStore& Preferences, const TArray<FModInstallation>& Installed, FPlan& Plan);

/** @brief Activates a validated selection without forcing World teardown.
 * @param Owner Subsystem owning the active GameInstance.
 * @param Plan Desired dependency-ordered package set.
 * @return Success, a pending restart or a loader failure.
 * @pre Caller serializes changes and has obtained the startup policy.
 */
FModManagementResult Transition(UModManagementSubsystem& Owner, const FPlan& Plan);
} // namespace Mod::Management::Profiles
