// Copyright (c) 2026 Nelaric Contributors
/** @file ModImportTask.h
 * @brief Blueprint access to local archive imports. All task events run on
 * the game thread.
 */
#pragma once

#include "Kismet/BlueprintAsyncActionBase.h"
#include "ModInstallation.h"
#include "Templates/SharedPointer.h"

#include "ModImportTask.generated.h"

/// Private transfer controls shared with the copy worker.
namespace Mod::Management::Private
{
struct FImportProgress;
}

/** @brief Shared output pins for all branches of the Blueprint async node.
 * @details TotalBytes is -1 while unknown. Only success carries an
 * installation. Failure carries a diagnostic.
 */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_FourParams(FModImportEvent, int64, BytesCopied, int64, TotalBytes,
                                              const FModInstallation&, Installation, const FString&, Error);

/** @brief A single cancellable import. The process retains the task from
 * activation through one terminal event.
 * @details Blueprint async nodes activate automatically. C++ callers bind
 * events before calling Activate().
 */
UCLASS(MinimalAPI, BlueprintType, meta = (ExposedAsyncProxy = "Task"))
class UModImportTask final : public UBlueprintAsyncActionBase
{
	GENERATED_BODY()

public:
	/** @brief Creates a dormant task for a local path or a platform document
	 * URI.
	 * @pre Call on the game thread. Keep the source readable until completion.
	 * @return A new task. Source access, policy and archive checks run after
	 * activation.
	 * @param ModPath Local path or system-authorized document reference.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Management", meta = (BlueprintInternalUseOnly = "true"))
	static MODMANAGEMENT_API UModImportTask* ImportMod(const FString& ModPath);

	/** @brief Starts this task once on the game thread.
	 * @validation Delegates import policy, copying and archive validation to
	 * ModManagement.
	 * @failure Reports rejection through OnFailed. Repeated activation has no
	 * effect.
	 */
	MODMANAGEMENT_API void Activate() override;

	/** @brief Requests cancellation on the game thread, including before
	 * activation.
	 * @post Until commit, cancellation discards the private copy. A completed
	 * task is unaffected.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Management")
	MODMANAGEMENT_API void Cancel();

	/** @brief Copy progress coalesced on the game thread. A complete copy still
	 * needs archive validation.
	 */
	UPROPERTY(BlueprintAssignable, Category = "Mod|Management")
	FModImportEvent OnProgress;

	/// The installed copy is visible in the process inventory.
	UPROPERTY(BlueprintAssignable, Category = "Mod|Management")
	FModImportEvent OnSucceeded;

	/// Import was rejected or the installation could not be committed.
	UPROPERTY(BlueprintAssignable, Category = "Mod|Management")
	FModImportEvent OnFailed;

	/// Cancellation took effect before commit.
	UPROPERTY(BlueprintAssignable, Category = "Mod|Management")
	FModImportEvent OnCancelled;

private:
	/// Original path or URI. The platform file source owns its interpretation.
	FString Source;

	/// Present from factory creation until the terminal event is selected.
	TSharedPtr<Mod::Management::Private::FImportProgress, ESPMode::ThreadSafe> Progress;

	/// Guards against reentrant activation from a delegate.
	bool bActivated = false;
};
