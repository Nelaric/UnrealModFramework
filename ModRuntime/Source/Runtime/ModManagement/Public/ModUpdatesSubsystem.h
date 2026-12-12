// Copyright (c) 2026 Nelaric Contributors
/** @file ModUpdatesSubsystem.h
 * @brief Subscription and release management in ModManagement.
 * @details All requests, events and snapshots are game-thread only.
 */
#pragma once

#include "ModInstallation.h"
#include "ModProvider.h"
#include "Subsystems/GameInstanceSubsystem.h"

#include "ModUpdatesSubsystem.generated.h"

namespace Mod::Management
{
class FUpdateScheduler;
}

/// One unit of work for a particular player and provider.
UENUM(BlueprintType)
enum class EModUpdateOperation : uint8
{
	/// Explicitly install a mod, then automatically follow its source.
	InstallAndSubscribe,
	/// Follow a mod on the provider.
	Subscribe,
	/// Stop following a mod without deleting installed packages.
	Unsubscribe,
	/// Refresh one provider's complete subscription list.
	SyncSubscriptions,
	/// Acquire a missing subscription through the download queue.
	InstallSubscription,
	/// Query the latest release of one installed mod.
	CheckForUpdates,
	/// Check and install a newer release if permitted.
	Update,
	/// Retrieve all releases with their provider-supplied notes.
	VersionHistory
};

/// A terminal result for one request, including background work.
USTRUCT(BlueprintType)
struct MODMANAGEMENT_API FModUpdateResult
{
	GENERATED_BODY()

	/// Unique request ID, replaced on retry.
	UPROPERTY(BlueprintReadOnly, Category = "Mod|Updates")
	FGuid RequestId;

	/// Requested operation, including unavailable or failed work.
	UPROPERTY(BlueprintReadOnly, Category = "Mod|Updates")
	EModUpdateOperation Operation = EModUpdateOperation::CheckForUpdates;

	/// Configured provider instance that handled this request.
	UPROPERTY(BlueprintReadOnly, Category = "Mod|Updates")
	FName Provider;

	/// Declared mod identity, invalid for an entire subscription list.
	UPROPERTY(BlueprintReadOnly, Category = "Mod|Updates")
	FGuid ModGuid;

	/// True for scheduled work and automatic follow-up requests.
	UPROPERTY(BlueprintReadOnly, Category = "Mod|Updates")
	bool bAutomatic = false;

	/** @brief Releases, subscriptions or a provider diagnostic.
	 * @details Items include Changelog for each available release.
	 * Successful checks with no newer release return an empty list.
	 * ActionUrl is for the game's UI and is never opened automatically.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Mod|Updates")
	FModProviderResult Result;

	/// The committed package for a successful installation.
	UPROPERTY(BlueprintReadOnly, Category = "Mod|Updates")
	FModInstallation Installation;
};

/// Delivered on the game thread only to the originating live session.
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FModUpdateFinished, ULocalPlayer*, Player, const FModUpdateResult&,
                                             Result);

/** @brief Manages subscriptions and updates for one game instance.
 * @details Pass a local player in this instance. Only dedicated servers
 * may pass null for their server session. Each provider has a separate
 * queue and cache per player. An account change retires their old work
 * and suppresses delivery to the new account. All calls run on the game
 * thread. Invalid handles or empty batches mean no work was accepted.
 * @par Cancellation
 * CancelRequest stops queued and cancellable work. Remote changes and
 * committed files can survive cancellation or session teardown.
 */
UCLASS(MinimalAPI)
class UModUpdatesSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	/** @brief Installs a requested mod and follows its actual source.
	 * @param Player Local player or dedicated server session.
	 * @param Listing Declared mod GUID and optional source and version.
	 * @return Update request ID, invalid for a rejected request.
	 * @details This explicit installation uses Acquire. OnUpdateFinished
	 * reports the installation and any automatic follow separately.
	 * Failed subscriptions leave the installed package in place.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Subscriptions")
	MODMANAGEMENT_API FGuid InstallAndSubscribe(ULocalPlayer* Player, const FModListing& Listing);

	/** @brief Follows a mod and allows a missing copy to be restored.
	 * @param Player Local player or dedicated server session.
	 * @param Listing Declared GUID and optional provider and item ID.
	 * @return Request ID, invalid for a missing identity or route.
	 * @post Automatic installation obeys the game's install policy.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Subscriptions")
	MODMANAGEMENT_API FGuid Subscribe(ULocalPlayer* Player, const FModListing& Listing);

	/** @brief Stops following an item without uninstalling it.
	 * @param Player Local player or dedicated server session.
	 * @param Listing Declared GUID and optional provider and item ID.
	 * @return Request ID, invalid for a missing identity or route.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Subscriptions")
	MODMANAGEMENT_API FGuid Unsubscribe(ULocalPlayer* Player, const FModListing& Listing);

	/** @brief Reconciles external subscriptions one provider at a time.
	 * @param Player Local player or dedicated server session.
	 * @param Provider One configured instance, or None for all.
	 * @return Accepted request IDs, one per supporting provider.
	 * @failure A partial response preserves the preceding snapshot.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Subscriptions")
	MODMANAGEMENT_API TArray<FGuid> SyncSubscriptions(ULocalPlayer* Player, FName Provider);

	/** @brief Reads confirmed subscriptions for the current account.
	 * @param Player Local player or dedicated server session.
	 * @return Last successful snapshots, empty for an unknown player.
	 */
	UFUNCTION(BlueprintPure, Category = "Mod|Subscriptions")
	MODMANAGEMENT_API TArray<FModListing> GetSubscriptions(ULocalPlayer* Player) const;

	/** @brief Checks installed versions without downloading them.
	 * @param Player Local player or dedicated server session.
	 * @param ModGuids Installed identities, empty for all eligible mods.
	 * @return Accepted IDs for managed mods with an enabled source.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Updates", meta = (AutoCreateRefTerm = "ModGuids"))
	MODMANAGEMENT_API TArray<FGuid> CheckForUpdates(ULocalPlayer* Player, const TArray<FGuid>& ModGuids);

	/** @brief Checks and installs newer versions through acquisition.
	 * @param Player Local player or dedicated server session.
	 * @param ModGuids Installed identities, empty for all eligible mods.
	 * @return Accepted IDs for individually cancellable updates.
	 * @validation Checks source and version locks again before install.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Updates", meta = (AutoCreateRefTerm = "ModGuids"))
	MODMANAGEMENT_API TArray<FGuid> UpdateMods(ULocalPlayer* Player, const TArray<FGuid>& ModGuids);

	/** @brief Reads known newer releases with their update notes.
	 * @param Player Local player or dedicated server session.
	 * @return Applicable releases from completed checks for this player.
	 */
	UFUNCTION(BlueprintPure, Category = "Mod|Updates")
	MODMANAGEMENT_API TArray<FModListing> GetAvailableUpdates(ULocalPlayer* Player) const;

	/** @brief Requests the release history including changelogs.
	 * @param Player Local player or dedicated server session.
	 * @param Listing GUID and optional route for an uninstalled mod.
	 * @return Request ID, invalid for an unavailable route or feature.
	 * @post OnUpdateFinished carries all pages in Result.Items.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Updates")
	MODMANAGEMENT_API FGuid QueryVersionHistory(ULocalPlayer* Player, const FModListing& Listing);

	/** @brief Reads unresolved failures for this account.
	 * @param Player Local player or dedicated server session.
	 * @return Recent failures including required login actions.
	 */
	UFUNCTION(BlueprintPure, Category = "Mod|Updates")
	MODMANAGEMENT_API TArray<FModUpdateResult> GetFailedRequests(ULocalPlayer* Player) const;

	/** @brief Retries unresolved requests under current policy.
	 * @param Player Local player or dedicated server session.
	 * @return New IDs for accepted retries. Never attempts login.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Updates")
	MODMANAGEMENT_API TArray<FGuid> RetryFailed(ULocalPlayer* Player);

	/** @brief Cancels one request for its originating player.
	 * @param Player Local player or dedicated server session.
	 * @param RequestId Handle from this subsystem.
	 * @return False for a stale handle or an irreversible install.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Updates")
	MODMANAGEMENT_API bool CancelRequest(ULocalPlayer* Player, FGuid RequestId);

	/// One terminal event per accepted request in a live session.
	UPROPERTY(BlueprintAssignable, Category = "Mod|Updates")
	FModUpdateFinished OnUpdateFinished;

public:
	/** @brief Captures the account for an explicit download.
	 * @param Player Local player or dedicated server session.
	 * @return A game-thread callback for the root installation.
	 * @details Capture at submission and invoke after a successful user
	 * download. Account changes invalidate the captured sessions.
	 * Automatic updates and dependency installs must not re-follow mods.
	 */
	TFunction<void(const FModInstallation&)> MakeAutoSubscribeCallback(ULocalPlayer* Player);

	/** @brief Starts automatic polling and inventory observation.
	 * @param Collection Initializes the acquisition dependency.
	 */
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;

	/// Retires account scopes and detaches pending work.
	virtual void Deinitialize() override;

private:
	/** @brief Captures structured errors from the acquisition queue.
	 * @param RequestId Acquisition handle, distinct from an update ID.
	 * @param Result Original diagnostic including any action URL.
	 * @param Installation Installed package, empty on failure.
	 */
	UFUNCTION()
	void OnAcquisitionFinished(FGuid RequestId, const FModProviderResult& Result, const FModInstallation& Installation);

	/// Owns local scopes and the game-instance schedule.
	TSharedPtr<Mod::Management::FUpdateScheduler> Scheduler;
};
