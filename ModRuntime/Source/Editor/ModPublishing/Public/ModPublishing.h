// Copyright (c) 2026 Nelaric Contributors
/** @file ModPublishing.h
 * @brief Editor and automation interfaces for author-controlled Mod
 * publication.
 * @details All calls and completions run on the game thread. Loading a
 * draft never starts a transfer.
 */
#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"
#include "ModProvider.h"

#include "ModPublishing.generated.h"

/** @brief A public image the author has already hosted. Local screenshots
 * are never uploaded implicitly.
 */
USTRUCT(BlueprintType)
struct MODPUBLISHING_API FModPublishScreenshot
{
	GENERATED_BODY()

	/** @brief Public HTTP(S) image URL. The first image also supplies the
	 * listing preview.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod|Publishing")
	FString Url;

	/// Plain text shown with the image link in the listing description.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod|Publishing")
	FString Caption;
};

/// One enabled provider instance and the author's choice of remote item.
USTRUCT(BlueprintType)
struct MODPUBLISHING_API FModPublishDestination
{
	GENERATED_BODY()

	/// Provider instance name from the game's distribution settings.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod|Publishing")
	FName Provider;

	/** @brief Existing remote work to associate explicitly. Empty uses the saved
	 * association or creates a new item.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod|Publishing")
	FString ItemId;

	/// Provider visibility for both creation and updates.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod|Publishing")
	FString Visibility = TEXT("Private");
};

/** @brief Serializable author inputs. Identity, version, target platforms
 * and native status come from the archives.
 */
USTRUCT(BlueprintType)
struct MODPUBLISHING_API FModPublishDraft
{
	GENERATED_BODY()

	/** @brief Standalone author .uproject, relative to the running project or
	 * absolute. Empty uses the running project.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod|Publishing")
	FString ProjectFile;

	/** @brief Explicit .mod files for one GUID and version, relative to the
	 * author project or absolute.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod|Publishing")
	TArray<FString> Files;

	/// Only these named provider instances receive the selected files, in order.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod|Publishing")
	TArray<FModPublishDestination> Destinations;

	/// Optional storefront title. Defaults to the package's own name.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod|Publishing")
	FString Title;

	/// Author's public display name.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod|Publishing")
	FString Author;

	/// Public item description before screenshot links.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod|Publishing", meta = (MultiLine = true))
	FString Description;

	/// Release notes for this version.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod|Publishing", meta = (MultiLine = true))
	FString Changelog;

	/// Public licensing terms or license identifier.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod|Publishing")
	FString License;

	/// Author-supplied discovery tags.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod|Publishing")
	TArray<FString> Tags;

	/// Provider category names.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod|Publishing")
	TArray<FString> Categories;

	/// Ordered, captioned links shared through the common listing contract.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mod|Publishing")
	TArray<FModPublishScreenshot> Screenshots;
};

/** @brief Selects an explicit release or a replay of failed destinations for
 * the same files.
 */
UENUM(BlueprintType)
enum class EModPublishMode : uint8
{
	/// Submit each selected archive, reusing an existing item per provider.
	Publish,
	/** @brief Submit only files whose latest recorded attempt failed for the
	 * selected version and provider.
	 */
	RetryFailed
};

/** @brief Receipt for one provider and one target archive, persisted before
 * proceeding to the next file.
 */
USTRUCT(BlueprintType)
struct MODPUBLISHING_API FModPublishReceipt
{
	GENERATED_BODY()

	/// Mod identity read from the package.
	UPROPERTY(BlueprintReadOnly, Category = "Mod|Publishing")
	FGuid Guid;

	/// Version read from this archive.
	UPROPERTY(BlueprintReadOnly, Category = "Mod|Publishing")
	FString Version;

	/// Provider instance that handled the operation.
	UPROPERTY(BlueprintReadOnly, Category = "Mod|Publishing")
	FName Provider;

	/// Remote item shared across target archives and versions on this provider.
	UPROPERTY(BlueprintReadOnly, Category = "Mod|Publishing")
	FString ItemId;

	/// Absolute upload source path used for retry selection.
	UPROPERTY(BlueprintReadOnly, Category = "Mod|Publishing")
	FString FilePath;

	/// Platforms covered by this archive.
	UPROPERTY(BlueprintReadOnly, Category = "Mod|Publishing")
	TArray<FString> Platforms;

	/// UTC completion time in ISO 8601.
	UPROPERTY(BlueprintReadOnly, Category = "Mod|Publishing")
	FString CompletedAt;

	/// True when the provider acknowledged publication and the item ID is known.
	UPROPERTY(BlueprintReadOnly, Category = "Mod|Publishing")
	bool bSuccess = false;

	/// Provider or local failure code, empty on success.
	UPROPERTY(BlueprintReadOnly, Category = "Mod|Publishing")
	FName ErrorCode;

	/// Failure details, empty on success.
	UPROPERTY(BlueprintReadOnly, Category = "Mod|Publishing")
	FString Error;

	/** @brief Interactive sign-in or consent URL for this call only. Excluded
	 * from saved history.
	 */
	UPROPERTY(Transient, BlueprintReadOnly, Category = "Mod|Publishing")
	FString ActionUrl;
};

/// Batch outcome or ordered history for a single Mod.
USTRUCT(BlueprintType)
struct MODPUBLISHING_API FModPublishReport
{
	GENERATED_BODY()

	/** @brief True if all selected transfers and history writes succeeded, or
	 * history was loaded.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Mod|Publishing")
	bool bSuccess = false;

	/// Batch-level error, including preflight or persistence failures.
	UPROPERTY(BlueprintReadOnly, Category = "Mod|Publishing")
	FString Error;

	/// Completed operations, oldest first, including partial successes on failure.
	UPROPERTY(BlueprintReadOnly, Category = "Mod|Publishing")
	TArray<FModPublishReceipt> Receipts;
};

/** @brief Receives one outcome on the game thread, possibly before
 * PublishMod returns.
 */
DECLARE_DYNAMIC_DELEGATE_OneParam(FOnModPublishComplete, const FModPublishReport&, Report);

/** @brief Explicit game-thread entry points for native Editor clients and
 * commandlets.
 */
namespace Mod::Publishing
{
/** @brief Publishes the selected files serially, using the provider's
 * returned item for subsequent targets.
 * @pre Called on the game thread with a bound completion and unchanged
 * source files until completion.
 * @validation Checks project, archives, provider selection, prior
 * associations and retry eligibility before upload.
 * @post Calls Complete once, possibly synchronously. The returned callable
 * requests cancellation on the game thread.
 * @failure Reports partial results. Remote successes cannot be rolled back
 * if a later file or local write fails.
 * @param Complete Receives the final outcome once.
 * @param Draft Author's publication metadata and target list.
 * @param Mode Requested publication behavior.
 */
MODPUBLISHING_API TFunction<void()> Publish(const FModPublishDraft& Draft, EModPublishMode Mode,
                                            TFunction<void(FModPublishReport)> Complete);
} // namespace Mod::Publishing

/** @brief Editor Blueprint operations shared with the headless ModPublishing
 * commandlet.
 */
UCLASS(MinimalAPI)
class UModPublishingLibrary final : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** @brief Reads a v6 package's identity and target metadata without mounting
	 * any payload.
	 * @validation Checks archive bounds, manifest and target records
	 * independently of host compatibility.
	 * @failure Clears Listing and returns false with Error.
	 * @param Error Diagnostic populated when the operation fails.
	 * @param FilePath Local archive path.
	 * @param Listing Listing metadata for the selected release.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Publishing")
	static MODPUBLISHING_API bool ReadModListing(const FString& FilePath, FModListing& Listing, FString& Error);

	/** @brief Stores an editable draft, including incomplete drafts, as JSON at
	 * the caller's chosen path.
	 * @validation Checks serialization and replacement. Publication performs
	 * all content checks.
	 * @failure Returns false with Error and leaves the existing draft intact.
	 * @param Draft Author's publication metadata and target list.
	 * @param Error Diagnostic populated when the operation fails.
	 * @param FilePath Local archive path.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Publishing")
	static MODPUBLISHING_API bool SavePublishDraft(const FString& FilePath, const FModPublishDraft& Draft,
	                                               FString& Error);

	/** @brief Reads a JSON draft without contacting providers.
	 * @validation Checks file access and reflected field types. Publication
	 * validates the selected archives.
	 * @failure Returns false with Error and clears Draft.
	 * @param Draft Author's publication metadata and target list.
	 * @param Error Diagnostic populated when the operation fails.
	 * @param FilePath Local archive path.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Publishing")
	static MODPUBLISHING_API bool LoadPublishDraft(const FString& FilePath, FModPublishDraft& Draft, FString& Error);

	/** @brief Returns local history and remote item associations for an author
	 * project and GUID.
	 * @validation Checks the .uproject and history identity. Missing history is
	 * an empty success.
	 * @failure Reports malformed or unreadable history without rewriting it.
	 * @param Guid Persistent identity assigned by the Mod author.
	 * @param ProjectFile Author project descriptor path.
	 * @return Saved outcomes for the selected project and Mod.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Publishing")
	static MODPUBLISHING_API FModPublishReport GetPublishHistory(const FString& ProjectFile, FGuid Guid);

	/** @brief Explicitly submits a draft or retries its failed files on the game
	 * thread.
	 * @pre Keep selected files unchanged until completion.
	 * @validation Delegates to Mod::Publishing::Publish. Complete must be bound
	 * to start.
	 * @failure A bound delegate receives partial receipts and the error once.
	 * @param Complete Receives the final outcome once.
	 * @param Draft Author's publication metadata and target list.
	 * @param Mode Requested publication behavior.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Publishing")
	static MODPUBLISHING_API void PublishMod(const FModPublishDraft& Draft, EModPublishMode Mode,
	                                         FOnModPublishComplete Complete);
};
