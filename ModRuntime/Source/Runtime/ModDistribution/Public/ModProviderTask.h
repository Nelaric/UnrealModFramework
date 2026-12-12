// Copyright (c) 2026 Nelaric Contributors
/** @file ModProviderTask.h
 * @brief Blueprint async operations for single-provider requests and
 * interactive session refresh.
 */
#pragma once

#include "Kismet/BlueprintAsyncActionBase.h"
#include "ModProvider.h"
#include "ModProviderTask.generated.h"

class APlayerController;

/** @brief Shared pins for transfer progress and the terminal event. Result
 * is meaningful on terminal branches only.
 */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FModProviderTaskEvent, int64, Transferred, int64, Total,
                                               const FModProviderResult&, Result);

/** @brief A game-thread task held alive by its pending completion. A null
 * controller denotes the server session.
 */
UCLASS(MinimalAPI, BlueprintType, meta = (ExposedAsyncProxy = "Task"))
class UModProviderTask final : public UBlueprintAsyncActionBase
{
	GENERATED_BODY()

public:
	/** @brief Creates a dormant provider task. None selects the configured
	 * default provider.
	 * @pre Supply a local controller or null. Keep transfer paths reserved
	 * until a terminal event.
	 * @validation Activation delegates configuration, login and request checks
	 * to the native dispatcher.
	 * @param Controller Controller of the local account, or null for a server.
	 * @param Provider Configured distribution instance name.
	 * @param Request Parameters for the current operation.
	 * @return An asynchronous task for this player and provider.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Distribution", meta = (BlueprintInternalUseOnly = "true"))
	static MODDISTRIBUTION_API UModProviderTask*
	ExecuteModProviderRequest(APlayerController* Controller, FName Provider, const FModProviderRequest& Request);

	/** @brief Creates a dormant interactive login or refresh task.
	 * @validation Activation reports missing login services and invalid
	 * controllers through OnFailed.
	 * @param Controller Controller of the local account, or null for a server.
	 * @param Provider Configured distribution instance name.
	 * @return Task that requests fresh credentials.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Distribution", meta = (BlueprintInternalUseOnly = "true"))
	static MODDISTRIBUTION_API UModProviderTask* RefreshModProviderSession(APlayerController* Controller,
	                                                                       FName Provider);

	/** @brief Starts the selected operation once and broadcasts exactly one
	 * terminal event, possibly inline.
	 */
	MODDISTRIBUTION_API void Activate() override;

	/** @brief Requests cancellation before or during execution. Repeated calls
	 * and late cancellation are ignored.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Distribution")
	MODDISTRIBUTION_API void Cancel();

	/// A provider reported transferred bytes. Total may be unknown.
	UPROPERTY(BlueprintAssignable, Category = "Mod|Distribution")
	FModProviderTaskEvent OnProgress;

	/// The operation completed successfully.
	UPROPERTY(BlueprintAssignable, Category = "Mod|Distribution")
	FModProviderTaskEvent OnSucceeded;

	/// The result contains a diagnostic and may include a user action URL.
	UPROPERTY(BlueprintAssignable, Category = "Mod|Distribution")
	FModProviderTaskEvent OnFailed;

	/// Cancellation took effect before completion.
	UPROPERTY(BlueprintAssignable, Category = "Mod|Distribution")
	FModProviderTaskEvent OnCancelled;

private:
	/** @brief Captures the player at creation so a removed controller cannot
	 * fall back to server credentials.
	 * @param Controller Controller of the local account, or null for a server.
	 * @param Provider Configured distribution instance name.
	 * @return A new deferred provider task.
	 */
	static UModProviderTask* Create(APlayerController* Controller, FName Provider);

	/** @brief Updates the shared output pins while activation is live.
	 * @param Bytes Data buffer for this operation.
	 * @param TotalBytes Source length in bytes, negative if unknown.
	 */
	void Report(int64 Bytes, int64 TotalBytes);

	/** @brief Selects one terminal event and releases the async proxy.
	 * @param Result Operation outcome or completed scan.
	 */
	void Finish(FModProviderResult Result);

	/// Weak to avoid retaining a removed player.
	TWeakObjectPtr<ULocalPlayer> Player;
	/// Instance argument as supplied by the caller.
	FName Instance;
	/// Stable request copy for activation.
	FModProviderRequest Input;
	/// Returned only for pending native work.
	TFunction<void()> Stop;
	/// Last reported byte count.
	int64 Transferred = 0;
	/// Last reported total or -1 when unknown.
	int64 Total = -1;
	/// True only for an explicitly null controller.
	bool bServer = false;
	/// Selects interactive authentication instead of a provider operation.
	bool bRefresh = false;
	/// Protects against reentrant activation.
	bool bActivated = false;
	/// Cancellation may arrive before the native cancel action is available.
	bool bCancelRequested = false;
	/// Set before broadcasting terminal events.
	bool bFinished = false;
};
