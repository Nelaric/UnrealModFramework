// Copyright (c) 2026 Nelaric Contributors
/** @file ProfileRuntime.h
 * @brief Coordinates ModManagement changes with the shared game session.
 */
#pragma once

#include "Containers/Ticker.h"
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

/// Explicit profile requests retain their terminal synchronous result.
enum class EActivationSource
{
	/// Direct profile edits, retries and uninstall transactions.
	Request,
	/// A new installation or an external change to the inventory.
	Inventory
};

/// Owns the admission policy through a potentially deferred profile change.
struct FProfileActivation
{
	/// The original GameInstance can close while the worker builds assets.
	TWeakObjectPtr<UModManagementSubsystem> Owner;
	/// Narrowed policy to reuse when reopening the selected session.
	Loader::FLoadPolicy Policy;
	/// Number of new installations the loader must account for.
	int32 ExpectedCount = 0;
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

	/// A new inventory selection awaiting a terminal loader callback.
	TOptional<FProfileActivation> PendingActivation;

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

	/// Coalesces inventory changes while another selection is being committed.
	FTSTicker::FDelegateHandle DeferredInventory;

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

	/** @brief Resumes inventory reconciliation outside loader callbacks.
	 * @return True while the next selection must still wait.
	 */
	bool RetryInventory(float);

	/** @brief Applies one inventory snapshot after the previous batch settles.
	 * @param bDeferred True to preserve the outcome of an unchanged batch.
	 * @pre Call on the game thread outside an active loader transaction.
	 */
	void RefreshInventory(bool bDeferred);

	/** @brief Records terminal activation results for all GameInstances.
	 * @param Origin Startup or a deferred profile load.
	 * @param Path Source directory supplied by the loader.
	 * @param Results Borrowed results valid until this callback returns.
	 */
	void Loaded(Loader::ELoadOrigin Origin, const FString& Path, TConstArrayView<Loader::FLoadResult> Results);

	/** @brief Updates the selected plan and requests a live transition.
	 * @param Owner Subsystem whose session may be drained.
	 * @param Plan Successfully validated desired selection.
	 * @param Source Operation requesting activation.
	 * @return Runtime outcome after the desired selection is recorded.
	 */
	FModManagementResult Activate(UModManagementSubsystem& Owner, FPlan&& Plan, EActivationSource Source);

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
 * @param Source Only automatic inventory changes may complete later.
 * @return Success, deferral, a pending restart or a loader failure.
 * @pre Caller serializes changes and has obtained the startup policy.
 */
FModManagementResult Transition(UModManagementSubsystem& Owner, const FPlan& Plan, EActivationSource Source);

/** @brief Records a mount attempt and resumes the original game session.
 * @param Activation Captured owner, admission policy and expected count.
 * @param Results Terminal results in the loader's original order.
 * @validation Checks every outcome and the owner's lifetime before restart.
 * @return Success or a terminal diagnostic for the requested batch.
 */
FModManagementResult FinishActivation(const FProfileActivation& Activation,
                                      TConstArrayView<Loader::FLoadResult> Results);
} // namespace Mod::Management::Profiles
