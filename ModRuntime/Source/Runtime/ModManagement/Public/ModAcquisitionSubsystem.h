// Copyright (c) 2026 Nelaric Contributors
/** @file ModAcquisitionSubsystem.h
 * @brief Asynchronous catalog aggregation and acquisition for one game
 * instance.
 * @details Operations and callbacks run on the game thread. A request ID
 * identifies a single operation, never a Mod. The package manifest supplies
 * the authoritative GUID and version.
 */
#pragma once

#include "CoreMinimal.h"
#include "ModInstallation.h"
#include "ModProvider.h"
#include "ModProfileTypes.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "ModAcquisitionSubsystem.generated.h"

namespace Mod::Management
{
class FTransferQueue;
/// Reports success with an installed package or a diagnostic.
using FAcquired = TFunction<void(bool, FModInstallation, FString)>;
} // namespace Mod::Management

/// One search result with independently selectable releases and platforms.
USTRUCT(BlueprintType)
struct MODMANAGEMENT_API FModCatalogEntry
{
	GENERATED_BODY()

	/// The preferred source on this result page.
	UPROPERTY(BlueprintReadOnly, Category = "Mod")
	FModListing Listing;

	/// All matching sources, including the preferred record.
	UPROPERTY(BlueprintReadOnly, Category = "Mod")
	TArray<FModListing> Sources;
};

/** @brief Aggregation is partial if a source failed. A diagnostics map
 * preserves those failures.
 */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FModSearchFinished, FGuid, RequestId, const TArray<FModCatalogEntry>&,
                                               Results, const TArray<FModProviderResult>&, Failures);
/** @brief Progress is relative to the package currently being fetched,
 * including dependencies.
 */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_FiveParams(FModTransferProgress, FGuid, RequestId, FGuid, ModGuid, int64, Received,
                                              int64, Total, float, BytesPerSecond);
/** @brief Completion of an explicit pack install. A pending restart is a
 * successful profile change.
 */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FModPackInstalled, FGuid, RequestId, const FModManagementResult&, Result);
/** @brief A failed transfer reports an error code and may include a platform
 * authorization URL.
 */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FModTransferFinished, FGuid, RequestId, const FModProviderResult&,
                                               Result, const FModInstallation&, Installation);
/// A paused login can be resumed after the game updates its platform session.
DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FModTransferAction, FGuid, RequestId, FName, Provider,
                                               const FModProviderResult&, Reason);

/** @brief Combines enabled sources and installs selected archives by GUID.
 * @details Resolves alternate versions and dependencies before submitting
 * the first installation. All calls are game-thread only. Importing a local
 * file has its own independent policy.
 */
UCLASS(MinimalAPI, BlueprintType)
class UModAcquisitionSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	/** @brief Starts one catalog page per selected source, grouped by declared
	 * GUID.
	 * @param Player Local account, or null for the server.
	 * @param Query Filters and page. Listing.Provider restricts the query to
	 * one source.
	 * @return Correlation ID for OnSearchFinished.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Distribution")
	MODMANAGEMENT_API FGuid SearchMods(ULocalPlayer* Player, const FModProviderRequest& Query);

	/** @brief Downloads by identity for the first local player, or the server
	 * when headless.
	 * @return A queue ID. Completion reports an invalid GUID or unavailable
	 * source.
	 * @param Guid Persistent identity assigned by the Mod author.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Distribution")
	MODMANAGEMENT_API FGuid DownloadMod(FGuid Guid);

	/** @brief Enqueues an exact listing or a GUID with optional version and
	 * source preferences.
	 * @return Queue ID. The installation switch controls whether the result is
	 * cached or installed.
	 * @param Listing Listing metadata for the selected release.
	 * @param Player Local account owner, or null for a server session.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Distribution")
	MODMANAGEMENT_API FGuid DownloadFrom(ULocalPlayer* Player, const FModListing& Listing);

	/** @brief Obtains missing releases and activates a portable pack as a new
	 * pinned profile.
	 * @param Player The local player to authenticate, or null for server
	 * installation.
	 * @param Json Portable pack emitted by ExportModPack.
	 * @param Name New profile label, or empty to use the pack's label.
	 * @return Operation ID for OnModPackInstalled. Does not replace a
	 * conflicting profile.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Distribution")
	MODMANAGEMENT_API FGuid InstallModPack(ULocalPlayer* Player, const FString& Json, const FString& Name);

	/** @brief Queues each record independently and returns task IDs in input
	 * order.
	 * @param Listings Catalog releases to queue in order.
	 * @param Player Local account owner, or null for a server session.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Distribution")
	MODMANAGEMENT_API TArray<FGuid> DownloadBatch(ULocalPlayer* Player, const TArray<FModListing>& Listings);

	/** @brief Runs an explicit download and installation, including required
	 * packages.
	 * @param Player Local player or null for a dedicated server.
	 * @param Listing Identity or concrete listing, with optional exact version.
	 * @param Done Called once on the game thread, including cancellation or
	 * shutdown.
	 * @return Request ID. This explicit command installs even when automatic
	 * install is off.
	 */
	MODMANAGEMENT_API FGuid Acquire(ULocalPlayer* Player, const FModListing& Listing, Mod::Management::FAcquired Done);

	/** @brief Restricts an acquisition and every recursively fetched dependency
	 * to a local allowlist.
	 * @pre The caller intersects the game's enabled providers with any remote
	 * list before submitting.
	 * @failure An empty intersection denies acquisition.
	 * @return Task ID or an invalid GUID on immediate rejection.
	 * @param AllowedProviders Locally authorized sources for the dependency
	 * tree.
	 * @param Done Receives the install result and diagnostic.
	 * @param Listing Listing metadata for the selected release.
	 * @param Player Local account owner, or null for a server session.
	 */
	MODMANAGEMENT_API FGuid AcquireRestricted(ULocalPlayer* Player, const FModListing& Listing,
	                                          const TArray<FName>& AllowedProviders, Mod::Management::FAcquired Done);

	/** @brief Queues a completed download for installation. An unknown cache ID
	 * returns an invalid task ID.
	 * @param DownloadId Identifier returned for the cached download.
	 * @param Player Local account owner, or null for a server session.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Distribution")
	MODMANAGEMENT_API FGuid InstallCachedMod(ULocalPlayer* Player, FGuid DownloadId);

	/** @brief Removes the cached download for this request. Never removes
	 * installed or user-owned content.
	 * @param DownloadId Identifier returned for the cached download.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Distribution")
	MODMANAGEMENT_API bool DiscardDownload(FGuid DownloadId);

	/** @brief Changes a waiting task's priority. Larger priorities go first and
	 * ties preserve submission order.
	 * @param Priority Scheduling rank for the queued transfer.
	 * @param TaskId Identifier returned when queuing the request.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Distribution")
	MODMANAGEMENT_API bool SetDownloadPriority(FGuid TaskId, int32 Priority);

	/** @brief Pauses a queued or fetching task. Providers without resumable
	 * transfers may restart the transfer.
	 * @param TaskId Identifier returned when queuing the request.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Distribution")
	MODMANAGEMENT_API bool PauseDownload(FGuid TaskId);

	/** @brief Resumes a paused task, including a task waiting for user
	 * authorization.
	 * @param TaskId Identifier returned when queuing the request.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Distribution")
	MODMANAGEMENT_API bool ResumeDownload(FGuid TaskId);

	/** @brief Cancels before installation starts. Once commit begins
	 * cancellation returns false.
	 * @param TaskId Identifier returned when queuing the request.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Distribution")
	MODMANAGEMENT_API bool CancelDownload(FGuid TaskId);

	/// Reports the final activation outcome or the first missing download.
	UPROPERTY(BlueprintAssignable, Category = "Mod|Distribution")
	FModPackInstalled OnModPackInstalled;

	/// One event per finished catalog operation while the game instance is live.
	UPROPERTY(BlueprintAssignable, Category = "Mod|Distribution")
	FModSearchFinished OnSearchFinished;

	/// Current transfer progress and average speed in bytes per second.
	UPROPERTY(BlueprintAssignable, Category = "Mod|Distribution")
	FModTransferProgress OnDownloadProgress;

	/// The game can complete the provider action and call ResumeDownload.
	UPROPERTY(BlueprintAssignable, Category = "Mod|Distribution")
	FModTransferAction OnDownloadActionRequired;

	/** @brief Per-request terminal result. A cache-only result has a path and an
	 * empty installation.
	 */
	UPROPERTY(BlueprintAssignable, Category = "Mod|Distribution")
	FModTransferFinished OnDownloadFinished;

public:
	/** @brief Creates the game-instance queue without contacting external
	 * platforms.
	 * @param Collection Subsystems owned by the current game instance.
	 */
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	/// Detaches the game instance and cancels pending requests.
	virtual void Deinitialize() override;

private:
	/** @brief Queue state outlives the UObject only until the current
	 * installation callback finishes.
	 */
	TSharedPtr<Mod::Management::FTransferQueue> Queue;
};
