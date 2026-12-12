// Copyright (c) 2026 Nelaric Contributors
/** @file ModProvider.h
 * @brief Shared ModDistribution data and game-thread provider contract.
 * @details The dispatcher checks configuration, capabilities and session
 * policy. Providers own protocol validation and write downloads only to the
 * supplied staging path.
 */
#pragma once

#include "CoreMinimal.h"
#include "ModProvider.generated.h"

class ULocalPlayer;

/// Operations supported independently by each provider instance.
UENUM(BlueprintType)
enum class EModProviderOperation : uint8
{
	/// Browse the catalog with optional filters.
	Search,
	/// Read one remote item.
	Details,
	/// List the available releases of an item.
	Versions,
	/// Fetch a package into the caller's staging file.
	Download,
	/// Follow an item for the current account.
	Subscribe,
	/// Stop following an item for the current account.
	Unsubscribe,
	/// List the current account's subscriptions.
	Subscriptions,
	/// Upload a release from the caller's local file.
	Publish,
	/// Retrieve provider-specific usage counters.
	Statistics,
	/// Check service availability.
	CheckConnection
};

/// A remote record. Only a declared GUID identifies a mod across providers.
USTRUCT(BlueprintType)
struct MODDISTRIBUTION_API FModListing
{
	GENERATED_BODY()

	/** @brief Author-supplied identity. An invalid GUID means the remote record
	 * has no known identity.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod Distribution")
	FGuid Guid;

	/// Configured instance that owns ItemId.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod Distribution")
	FName Provider;

	/** @brief Opaque provider-local locator. Never derive a GUID from it or from
	 * the display name.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod Distribution")
	FString ItemId;

	/** @brief Requested or returned release. Empty selects the provider's
	 * default release.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod Distribution")
	FString Version;

	/// Localized display name when available.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod Distribution")
	FString Name;

	/// Catalog description supplied by the publisher.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod Distribution")
	FString Description;

	/// Attribution text, independent of mod identity.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod Distribution")
	FString Author;

	/// Remote package location when exposed by the service.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod Distribution")
	FString DownloadUrl;

	/// Remote preview image location.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod Distribution")
	FString PreviewUrl;

	/// Release notes for this version.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod Distribution")
	FString Changelog;

	/// Publisher's license designation.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod Distribution")
	FString License;

	/// Last modification timestamp returned by the provider.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod Distribution")
	FString UpdatedAt;

	/// Initial publication timestamp returned by the provider.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod Distribution")
	FString PublishedAt;

	/// Searchable labels.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod Distribution")
	TArray<FString> Tags;

	/// Catalog categories.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod Distribution")
	TArray<FString> Categories;

	/// Target platforms declared for this release.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod Distribution")
	TArray<FString> Platforms;

	/// Package size in bytes when known.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod Distribution")
	int64 Size = 0;

	/// Download count reported by the provider.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod Distribution")
	int64 Downloads = 0;

	/// Subscription count reported by the provider.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod Distribution")
	int64 Subscribers = 0;

	/// Provider-reported rating.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod Distribution")
	float Rating = 0.0f;

	/// Required mods identified only by GUID.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod Distribution")
	TArray<FGuid> Dependencies;

	/// True when the release declares native code.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod Distribution")
	bool bNative = false;
};

/** @brief Input for one operation. Providers translate paging, filters and
 * visibility into their own protocol.
 */
USTRUCT(BlueprintType)
struct MODDISTRIBUTION_API FModProviderRequest
{
	GENERATED_BODY()

	/// Selects which fields the provider consumes.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod Distribution")
	EModProviderOperation Operation = EModProviderOperation::Search;

	/// Guid or ItemId selects the target. Version selects a particular release.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod Distribution")
	FModListing Listing;

	/// Free-text catalog search.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod Distribution")
	FString Query;

	/// Provider sort expression, empty for the service default.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod Distribution")
	FString Sort;

	/// Optional host version filter.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod Distribution")
	FString GameVersion;

	/// Optional target platform filter.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod Distribution")
	FString Platform;

	/** @brief Absolute local upload source or caller-reserved temporary download
	 * destination.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod Distribution")
	FString FilePath;

	/// Provider publication visibility.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod Distribution")
	FString Visibility;

	/// Zero-based page number.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod Distribution")
	int32 Page = 0;

	/// Requested number of records per page.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod Distribution")
	int32 PageSize = 20;

	/// Optional tag filters.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod Distribution")
	TArray<FString> Tags;

	/// Optional category filters.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod Distribution")
	TArray<FString> Categories;
};

/// Terminal result for one request, including cancellation or required login.
USTRUCT(BlueprintType)
struct MODDISTRIBUTION_API FModProviderResult
{
	GENERATED_BODY()

	/// True only when the requested operation completed successfully.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod Distribution")
	bool bSuccess = false;

	/// Human-readable failure without credentials.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod Distribution")
	FString Error;

	/// On download success, the exact destination supplied by the caller.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod Distribution")
	FString FilePath;

	/// Optional link for a user-mediated action. The dispatcher never opens it.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod Distribution")
	FString ActionUrl;

	/// Stable failure identifier such as LoginRequired or UserActionRequired.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod Distribution")
	FName ErrorCode;

	/// Returned records, each carrying its source instance and remote identifier.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod Distribution")
	TArray<FModListing> Items;

	/// Total matches across pages when known.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod Distribution")
	int32 Total = 0;
};

/** @brief Provider registration, capability queries and single-instance
 * dispatch. All calls run on the game thread.
 */
namespace Mod::Distribution
{
/** @brief Per-request snapshot. Never persist credentials or reuse them for
 * a different instance or user.
 */
struct FProviderContext
{
	/// Configured instance name.
	FName Provider;
	/// Full ModDistribution.Provider.InstanceName section in GameMod.
	FString Section;
	/// Game-supplied or local account identifier when available.
	FString AccountId;
	/// In-memory authorization supplied by the game, possibly empty.
	FString AccessToken;
	/// Current local user index, or INDEX_NONE without a local user.
	int32 LocalUserIndex = INDEX_NONE;

	/** @brief Reads an adapter-specific value from this instance's GameMod section.
	 * @param Key Provider setting to look up on the game thread.
	 * @return The configured string or an empty string for a missing key.
	 */
	MODDISTRIBUTION_API FString GetSetting(const TCHAR* Key) const;
};

/** @brief Transferred and total bytes. Providers may report a non-positive
 * total when unknown.
 */
using FProgress = TFunction<void(int64, int64)>;

/// One terminal game-thread delivery, which can occur before Execute returns.
using FComplete = TFunction<void(FModProviderResult)>;

/** @brief A provider instance can serve concurrent requests for different
 * local users.
 */
class IProvider
{
public:
	/// Releases the instance after outstanding operations have detached.
	virtual ~IProvider() = default;

	/** @brief Reports adapter capability independently of the current login.
	 * @pre Called on the game thread.
	 * @return True if the adapter implements Operation.
	 * @param Operation Requested provider capability.
	 */
	virtual bool Supports(EModProviderOperation Operation) const = 0;

	/** @brief Starts a request and returns an optional game-thread cancel
	 * action.
	 * @pre Supports(Operation) succeeded. Copy borrowed inputs needed after
	 * return.
	 * @validation Validate protocol inputs and authorization. Only Auto may try
	 * ambient credentials.
	 * @post Deliver Complete exactly once on the game thread. Write downloads
	 * only to Request.FilePath.
	 * @failure Report LoginRequired or UserActionRequired with ActionUrl when
	 * interaction is needed.
	 * @param Complete Receives the final outcome once.
	 * @param Context Player and provider data scoped to this request.
	 * @param Progress Receives transferred and expected byte counts.
	 * @param Request Parameters for the current operation.
	 */
	virtual TFunction<void()> Execute(const FProviderContext& Context, const FModProviderRequest& Request,
	                                  FProgress Progress, FComplete Complete) = 0;
};

/** @brief Creates an adapter for a configured instance name. Null means the
 * instance is unavailable.
 */
using FProviderFactory = TFunction<TSharedPtr<IProvider>(FName)>;

/** @brief Registers a type for all configured instances that select it.
 * @validation Rejects empty names, empty factories and duplicate
 * registrations.
 * @return True when registered. Unregister before unloading the
 * implementing module.
 * @param Factory Creates an adapter for a configured instance.
 * @param Type Registered provider implementation name.
 */
MODDISTRIBUTION_API bool RegisterProviderFactory(FName Type, FProviderFactory Factory);

/** @brief Cancels outstanding requests of Type and releases its instances.
 * Unknown types are ignored.
 * @param Type Registered provider implementation name.
 */
MODDISTRIBUTION_API void UnregisterProviderFactory(FName Type);

/** @brief Returns distinct enabled instances in configuration order, empty
 * when platform downloads are disabled.
 */
MODDISTRIBUTION_API TArray<FName> GetEnabledProviders();

/** @brief Checks effective capability, including feature switches and
 * provider availability.
 * @validation An empty Provider selects the configured default. Unavailable
 * instances return false.
 * @param Operation Requested provider capability.
 * @param Provider Configured distribution instance name.
 */
MODDISTRIBUTION_API bool Supports(FName Provider, EModProviderOperation Operation);

/** @brief Dispatches one operation for Player, or the separate server
 * session when Player is null.
 * @pre Call on the game thread with a completion callback and a
 * caller-owned path for file operations.
 * @validation Checks configuration, capability, request shape and login
 * policy before adapter dispatch.
 * @post Delivers one terminal result, possibly inline. The returned
 * optional cancellation action is idempotent.
 * @failure Reports dispatch and adapter failures through Complete.
 * @param Complete Receives the final outcome once.
 * @param Player Local account owner, or null for a server session.
 * @param Progress Receives transferred and expected byte counts.
 * @param Provider Configured distribution instance name.
 * @param Request Parameters for the current operation.
 */
MODDISTRIBUTION_API TFunction<void()> Execute(ULocalPlayer* Player, FName Provider, const FModProviderRequest& Request,
                                              FProgress Progress, FComplete Complete);
} // namespace Mod::Distribution
