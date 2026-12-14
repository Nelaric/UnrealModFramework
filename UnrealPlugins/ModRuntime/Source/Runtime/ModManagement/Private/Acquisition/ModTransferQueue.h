// Copyright (c) 2026 Nelaric Contributors
/** @file ModTransferQueue.h
 * @brief Private serialized installation queue. Catalog requests may run
 * concurrently with transfers.
 */
#pragma once

#include "ModAcquisitionSubsystem.h"
#include "ModLoader.h"
#include "ModPackageExtensions.h"

namespace Mod::Management
{
/// A pending requirement taken from a local manifest or supplied by the user.
struct FNeed
{
	FModListing Listing;
	Loader::FVersionRange Versions;
};

/** @brief Verified archive awaiting an ordered commit. Local entries have no
 * staging file.
 */
struct FReadyArchive
{
	Loader::FMountedPackage Package;
	FModListing Source;
	FString StagingFile;
	FModInstallation Existing;
};

/** @brief One logical request, including private staging files for
 * recursively acquired requirements.
 */
struct FTransfer
{
	using FDone = TFunction<void(bool, FModInstallation, FString)>;
	FGuid Id = FGuid::NewGuid();
	TWeakObjectPtr<ULocalPlayer> Player;
	bool bServer = false;
	bool bInstall = true;
	bool bPaused = false;
	bool bCommitting = false;
	bool bInspecting = false;
	bool bFetching = false;
	int32 Priority = 0;
	int32 Retries = 0;
	uint64 Generation = 0;
	FNeed Current;
	FModListing Selected;
	TArray<FNeed> Pending;
	TArray<FReadyArchive> Ready;
	TArray<FName> Providers;
	TArray<FName> AllowedProviders;
	TMap<FName, FString> Accounts;
	TArray<FModListing> Candidates;
	TArray<int32> Order;
	TArray<FModInstallation> Committed;
	FModInstallation RootInstallation;
	TMap<FGuid, FString> Pins;
	FGuid Root;
	FString Destination;
	FModProviderResult LastFailure;
	FDone Done;
	TFunction<void()> Cancel;
	/** @brief Deletes only private download paths, never paths supplied by
	 * providers or callers.
	 */
	~FTransfer();
};

/** @brief Completed downloads stay distinct from managed installations until
 * the user commits them.
 */
struct FCachedDownload
{
	FModListing Listing;
	FString Path;
};

/** @brief Game-thread coordinator. Weak callbacks and generation numbers
 * discard stale provider completions.
 */
class FTransferQueue final : public TSharedFromThis<FTransferQueue>
{
public:
	explicit FTransferQueue(UModAcquisitionSubsystem& InOwner);
	/** @brief Starts a catalog batch and groups results by stable identity after
	 * all responses arrive.
	 * @param Player Local account owner, or null for a server session.
	 * @param Request Parameters for the current operation.
	 */
	FGuid Search(ULocalPlayer* Player, FModProviderRequest Request);
	/** @brief Accepts an installation, a download or a previous cache entry.
	 * @param AllowedProviders Locally authorized sources for the dependency
	 * tree.
	 * @param CachedPath Private copy awaiting installation.
	 * @param Done Receives the install result and diagnostic.
	 * @param Listing Listing metadata for the selected release.
	 * @param Player Local account owner, or null for a server session.
	 * @param bInstall Whether to commit the downloaded archive.
	 */
	FGuid Enqueue(ULocalPlayer* Player, FModListing Listing, bool bInstall, FTransfer::FDone Done,
	              FString CachedPath = FString(), TArray<FName> AllowedProviders = {});
	/** @brief Takes ownership of a cache entry until the operation terminates.
	 * @param Id Identifier of the current task or remote item.
	 * @param Player Local account owner, or null for a server session.
	 */
	FGuid InstallCached(ULocalPlayer* Player, FGuid Id);
	bool Discard(FGuid Id);
	bool SetPriority(FGuid Id, int32 Priority);
	bool Pause(FGuid Id);
	bool Resume(FGuid Id);
	bool Cancel(FGuid Id);
	/// Detaches the subsystem before invoking cancellation callbacks.
	void Shutdown();

private:
	using FJob = TSharedPtr<FTransfer>;
	TWeakObjectPtr<UModAcquisitionSubsystem> Owner;
	TArray<FJob> Jobs;
	TMap<FGuid, FCachedDownload> Cached;
	TMap<FGuid, TArray<TFunction<void()>>> Searches;
	FJob Active;
	bool bScheduled = false;
	bool bClosed = false;
	FJob Find(FGuid Id) const;
	/** @brief Posts one pump rather than invoking completion before the caller
	 * has the returned ID.
	 */
	void Schedule();
	void Pump();
	void ResolveNext();
	void FindSource();
	void Fetch();
	void Request(FName Source, FModProviderRequest Query, TFunction<void(FModProviderResult)> OnResult);
	void Inspect(const FModInstallation& Existing);
	void Accept(Loader::FLoadResult Result, const FModInstallation& Existing);
	bool AddRequirements(const Loader::FMountedPackage& Package, FString& Error);
	void PrepareCommit();
	void CommitNext();
	void Reject(FName Code, FString Message);
	void Finish(FJob Job, FModProviderResult Result, FModInstallation Installation = {});
	void CompleteSearch(FGuid Id, TArray<FModProviderResult> Responses);
};
} // namespace Mod::Management
