// Copyright (c) 2026 Nelaric Contributors
/** @file ModUpdateSession.h
 * @brief Private game-thread update queues in ModManagement.
 * @details Installation history is shared. Account data stays in the
 * originating provider session and never goes to disk.
 */
#pragma once

#include "ModProviderSession.h"
#include "ModUpdatesSubsystem.h"

class UModAcquisitionSubsystem;

/// Subscription reconciliation and release checks within a game instance.
namespace Mod::Management
{
/** @brief Builds a credential-free local failure.
 * @param Code Stable error for game logic.
 * @param Message Diagnostic to show in the game's UI.
 * @return Failed provider result.
 */
FModProviderResult UpdateError(FName Code, FString Message);

/** @brief Compares canonical versions using the loader's rules.
 * @param Candidate Proposed release.
 * @param Current Installed or previously selected version.
 * @return True only for a strictly newer canonical release.
 */
bool IsNewerRelease(const FString& Candidate, const FString& Current);

/** @brief Tracks local releases independently of any provider login.
 * @details A previously installed release missing from the inventory
 * must not silently return after a sync or an automatic update.
 */
struct FUpdateInventory
{
	/// Highest local version per declared identity, including local files.
	TMap<FGuid, FModInstallation> Installed;

	/// Read user history once when distribution becomes enabled.
	bool bHistoryLoaded = false;

	/// Previously observed GUIDs and versions from user settings.
	TSet<FString> Observed;

	/// Serializes competing acquisitions from different local players.
	TSet<FGuid> Acquiring;

	/// Replaces the local snapshot and remembers newly observed releases.
	void Refresh();

	/** @brief Tests whether a release has already been installed.
	 * @param Guid Declared identity.
	 * @param Version Exact version, empty for any release.
	 * @return True for a known GUID or exact GUID and version pair.
	 */
	bool HasSeen(FGuid Guid, const FString& Version) const;
};

/// A queued intent. Retries always repeat discovery under current policy.
struct FUpdateRequest
{
	/// Assigned at acceptance, never reused on retry.
	FGuid Id;

	/// Determines the provider operation and any installation step.
	EModUpdateOperation Operation = EModUpdateOperation::CheckForUpdates;

	/// Only identity and source fields are forwarded to acquisition.
	FModListing Target;

	/// Background work has stricter policy than an explicit request.
	bool bAutomatic = false;

	/// Only an explicit new subscription can restore a missing package.
	bool bRestore = false;

	/// Number of consecutive automatic retries.
	int32 Attempts = 0;
};

/// An unresolved request retained only in its originating account.
struct FUpdateFailure
{
	/// Original intent without any in-flight request state.
	FUpdateRequest Request;

	/// Diagnostic and optional game-mediated login action.
	FModUpdateResult Outcome;

	/// Monotonic time in seconds, zero for manual retry only.
	double RetryAt = 0.0;
};

/** @brief Serializes mutations and paged reads for one account.
 * @details The scheduler owns this scope. Asynchronous callbacks take
 * weak references and check both the session and the active request.
 */
class FUpdateSession : public TSharedFromThis<FUpdateSession>
{
public:
	/** @brief Captures the resolved identity without retaining a token.
	 * @param InOwner Owning game instance subsystem.
	 * @param InPlayer Live player or null for the dedicated server.
	 * @param InAccount Public session snapshot for this provider.
	 * @param InInventory Shared installation history.
	 */
	FUpdateSession(UModUpdatesSubsystem* InOwner, ULocalPlayer* InPlayer, const FModProviderSession& InAccount,
	               const TSharedRef<FUpdateInventory>& InInventory);

	/** @brief Tests a local player and route before accessing state.
	 * @param Candidate Local player or null for a dedicated server.
	 * @param Provider Instance to match, or None for any provider.
	 * @return True for the same player, route and live account.
	 */
	bool Matches(ULocalPlayer* Candidate, FName Provider) const;

	/** @brief Detects player removal, sign-out and route changes.
	 * @return True while the original identity may still receive results.
	 */
	bool IsCurrent() const;

	/// Suppresses future callbacks and cancels reversible work.
	void Retire();

	/** @brief Starts due work without recursing on inline completion.
	 * @param Now Monotonic time in seconds.
	 * @param Settings Current feature switches.
	 */
	void Tick(double Now, const FModDistributionSettings& Settings);

	/** @brief Accepts an intent for this account.
	 * @param Request Target identity and requested operation.
	 * @return New or matching pending ID, invalid if disabled or full.
	 */
	FGuid Enqueue(FUpdateRequest Request);

	/** @brief Schedules requests for eligible installed versions.
	 * @param Operation Check or update.
	 * @param ModGuids Optional restriction to selected identities.
	 * @param bAutomatic True for periodic checks.
	 * @return IDs accepted for this route.
	 */
	TArray<FGuid> QueueInstalled(EModUpdateOperation Operation, const TArray<FGuid>& ModGuids, bool bAutomatic);

	/** @brief Requeues failures under the current policy.
	 * @param Now Monotonic seconds, zero for an explicit retry.
	 * @return IDs of accepted retries.
	 */
	TArray<FGuid> Retry(double Now);

	/** @brief Cancels work if it has not reached the commit point.
	 * @param Id Update request handle.
	 * @return True when cancelled.
	 */
	bool Cancel(FGuid Id);

	/** @brief Captures a terminal acquisition diagnostic.
	 * @param Id Acquisition handle.
	 * @param Result Structured provider error.
	 */
	void HandleTransferResult(FGuid Id, const FModProviderResult& Result);

	/** @brief Queues a follow only for a committed user download.
	 * @param Installed Verified root installation from acquisition.
	 * @validation Requires a matching source and the original login.
	 */
	void FollowInstallation(const FModInstallation& Installed);

	/// Provider login snapshot. Credentials remain in ModDistribution.
	const FModProviderSession Account;

	/// Confirmed subscriptions from complete reads and accepted writes.
	TMap<FGuid, FModListing> Subscriptions;

	/// Newer releases from the last successful check of each mod.
	TMap<FGuid, FModListing> Updates;

	/// Recent unresolved failures, isolated by account.
	TArray<FUpdateFailure> Failures;

private:
	/** @brief Tests the current operation against live feature switches.
	 * @param Request Original intent to evaluate.
	 * @param Settings Latest configuration snapshot.
	 * @return True if the intent may be dispatched.
	 */
	bool IsEnabled(const FUpdateRequest& Request, const FModDistributionSettings& Settings) const;

	/** @brief Checks for an unsubscribe that supersedes a follow-up.
	 * @param Guid Mod for which an automatic write is being considered.
	 * @return True if a pending removal should block the write.
	 */
	bool IsRemoving(FGuid Guid) const;

	/// Dispatches the current request after checking its source.
	void Start();

	/// Sends one provider page, allowing synchronous terminal callbacks.
	void FetchPage();

	/** @brief Validates one complete provider response.
	 * @param Response Terminal provider result for the current page.
	 * @failure Discards the partial read and preserves cached results.
	 */
	void Receive(FModProviderResult Response);

	/** @brief Merges a page into the uncommitted response.
	 * @param Response Provider page to consume.
	 * @return True when the complete snapshot is ready for processing.
	 */
	bool CollectPage(FModProviderResult& Response);

	/** @brief Publishes subscription changes and queues missing mods.
	 * @param Response Confirmed mutation or complete remote list.
	 */
	void ApplySubscriptions(FModProviderResult Response);

	/** @brief Resolves an update against the current local version.
	 * @param Response Candidate releases from the recorded source.
	 */
	void ApplyReleases(FModProviderResult Response);

	/** @brief Starts installation through the game acquisition queue.
	 * @param Release Verified source and exact release if known.
	 * @validation Rechecks mutable policy and pins before acquisition.
	 */
	void Install(const FModListing& Release);

	/** @brief Handles a terminal acquisition in the same live account.
	 * @param bSuccess Whether the requested package was installed.
	 * @param Installed Committed installation on success.
	 * @param Error Failure message from acquisition.
	 */
	void InstalledMod(bool bSuccess, FModInstallation Installed, FString Error);

	/** @brief Resolves the acquisition subsystem for cancellation.
	 * @return The live acquisition subsystem or null during shutdown.
	 */
	UModAcquisitionSubsystem* Acquisition() const;

	/** @brief Cancels an active transfer before publishing a failure.
	 * @param Reason Cancellation or provider diagnostic.
	 * @return False if installation can no longer be interrupted.
	 */
	bool StopActive(FModProviderResult Reason);

	/** @brief Delivers one terminal result after detaching the request.
	 * @param Result Provider result or local diagnostic.
	 * @param Installation Committed package, empty without an install.
	 */
	void Finish(FModProviderResult Result, FModInstallation Installation = {});

	/** @brief Notifies the owner after all queue mutations are complete.
	 * @param Request Completed intent.
	 * @param Outcome Outcome for the game's event and retry list.
	 */
	void Publish(const FUpdateRequest& Request, FModUpdateResult Outcome);

	/// Neither an outstanding request nor a callback keeps a game alive.
	TWeakObjectPtr<UModUpdatesSubsystem> Owner;

	/// Never reinterpret a stale weak player as a server request.
	TWeakObjectPtr<ULocalPlayer> Player;

	/// Only an explicit server scope may dispatch with a null player.
	const bool bServer;

	/// Platform identity at creation, independent of game credentials.
	FPlatformUserId PlatformUser;

	/// Engine login can change independently of provider credentials.
	FString LocalAccount;

	/// Shared local version and removal state.
	TSharedRef<FUpdateInventory> Inventory;

	/// Ordered work for this account. One request runs at a time.
	TArray<FUpdateRequest> Pending;

	/// Intent held across pages and any subsequent acquisition.
	TOptional<FUpdateRequest> Active;

	/// Operation selected at the start of discovery.
	EModProviderOperation ReadOperation = EModProviderOperation::Details;

	/// Zero-based page number in the current read.
	int32 Page = 0;

	/// Largest total reported during this paginated read.
	int32 ExpectedTotal = 0;

	/// Complete pages collected so far, never exposed on partial failure.
	TArray<FModListing> Collected;

	/// Distinct subscription GUIDs or release versions already received.
	TSet<FString> PageKeys;

	/// Dispatch the next page on the next tick to bound inline callbacks.
	bool bMorePages = false;

	/// Optional cancellation closure for the current provider page.
	TFunction<void()> CancelProvider;

	/// Queue ID while acquiring a release.
	FGuid TransferId;

	/// Fallback if a failed acquisition omits the detailed event.
	TOptional<FString> TransferFailure;

	/// Exact source and release requested from the acquisition subsystem.
	FModListing RequestedRelease;

	/// Suppresses synchronous terminal callbacks during cancellation.
	bool bStopping = false;

	/// Retired scopes reject all callbacks, including inline cancellation.
	bool bRetired = false;

	/// Next subscription refresh in monotonic seconds.
	double NextSync = 0.0;

	/// Next installed release check in monotonic seconds.
	double NextCheck = 0.0;

	/// Expiration of the current provider request in monotonic seconds.
	double Deadline = 0.0;
};
} // namespace Mod::Management
