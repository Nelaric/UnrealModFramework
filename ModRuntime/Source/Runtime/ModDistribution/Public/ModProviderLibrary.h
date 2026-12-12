// Copyright (c) 2026 Nelaric Contributors
/** @file ModProviderLibrary.h
 * @brief Game-thread Blueprint queries, provider registration and session management for ModDistribution.
 * @details A null controller selects the server session. A remote controller cannot select a local identity.
 */
#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"
#include "ModProviderSession.h"
#include "ModProviderLibrary.generated.h"

class APlayerController;
class UModProviderReply;

/// Per-call inputs for a trusted Blueprint adapter or login service. Do not persist the token.
USTRUCT(BlueprintType)
struct MODDISTRIBUTION_API FModProviderBlueprintContext
{
	GENERATED_BODY()

	/// Instance name, section and effective authorization policy.
	UPROPERTY(BlueprintReadOnly, Category = "Mod Distribution")
	FModProviderSettings Settings;

	/// User identity selected for this request, empty for anonymous access.
	UPROPERTY(BlueprintReadOnly, Category = "Mod Distribution")
	FString AccountId;

	/// Game-provided token, empty when absent, expired or anonymous.
	UPROPERTY(Transient, BlueprintReadOnly, Category = "Mod Distribution")
	FString AccessToken;

	/// Player slot, or INDEX_NONE when the request carries no local identity.
	UPROPERTY(BlueprintReadOnly, Category = "Mod Distribution")
	int32 LocalUserIndex = INDEX_NONE;
};

/// Called once per request. Retain Reply to finish asynchronously and observe cancellation.
DECLARE_DYNAMIC_DELEGATE_ThreeParams(FModBlueprintProviderHandler, const FModProviderBlueprintContext&, Context,
                                     const FModProviderRequest&, Request, UModProviderReply*, Reply);

/// Supply credentials with CompleteLogin or report an error with Complete. Only interactive calls may open UI.
DECLARE_DYNAMIC_DELEGATE_ThreeParams(FModBlueprintLoginHandler, const FModProviderBlueprintContext&, Context, bool,
                                     bInteractive, UModProviderReply*, Reply);

/// Stop any outstanding external work and discard this reply when cancellation is delivered.
DECLARE_DYNAMIC_MULTICAST_DELEGATE(FModProviderReplyCancelled);

/// Single-use reply retained by the dispatcher until completion or cancellation, including inline callbacks.
UCLASS(MinimalAPI, BlueprintType)
class UModProviderReply final : public UObject
{
	GENERATED_BODY()

public:
	/// Reports byte progress while a transfer is active. A non-positive total represents an unknown size.
	UFUNCTION(BlueprintCallable, Category = "Mod|Distribution")
	void ReportProgress(int64 Transferred, int64 Total);

	/** @brief Completes an adapter operation or reports a login failure.
	 * @validation The dispatcher checks file delivery and item provenance. Late calls have no effect.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Distribution")
	void Complete(const FModProviderResult& Result);

	/** @brief Supplies a successful login to the waiting player session.
	 * @validation The session checks account continuity, token presence and expiry. Only login replies accept this call.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Distribution")
	void CompleteLogin(const FModProviderCredentials& Credentials);

	/// Broadcast after the request has detached. Further reports and completions are ignored.
	UPROPERTY(BlueprintAssignable, Category = "Mod|Distribution")
	FModProviderReplyCancelled OnCancelled;

	/** @brief Attaches the internal completion bridge to a newly allocated reply.
	 * @pre Called once by the adapter or session bridge before firing the Blueprint event.
	 * @return An action that keeps the reply reachable and can revoke it on the game thread.
	 */
	TFunction<void()> Open(Mod::Distribution::FProgress Progress, Mod::Distribution::FSessionComplete CompleteCallback,
	                       bool bForLogin);

private:
	/// Optional transfer observer.
	Mod::Distribution::FProgress ProgressCallback;
	/// Consumed before entering external completion code.
	Mod::Distribution::FSessionComplete Response;
	/// Allows credential delivery only for game login callbacks.
	bool bLogin = false;
};

/// Blueprint access to the same registry, policy and player sessions used by native callers.
UCLASS(MinimalAPI)
class UModProviderLibrary final : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/// Reads current game configuration including the local import fallback.
	UFUNCTION(BlueprintPure, Category = "Mod|Distribution")
	static FModDistributionSettings GetModDistributionSettings();

	/// Returns enabled names in configuration order. A disabled master switch yields an empty list.
	UFUNCTION(BlueprintPure, Category = "Mod|Distribution")
	static TArray<FName> GetEnabledModProviders();

	/// Resolves an enabled provider, or the default for None. Returns false and clears Settings on failure.
	UFUNCTION(BlueprintPure, Category = "Mod|Distribution")
	static bool GetModProviderSettings(FName Provider, FModProviderSettings& Settings);

	/// Checks configured operations and the registered adapter's capabilities without initiating login.
	UFUNCTION(BlueprintPure, Category = "Mod|Distribution")
	static bool SupportsModProviderOperation(FName Provider, EModProviderOperation Operation);

	/** @brief Registers a Blueprint event as a provider factory for Type.
	 * @pre Keep the event target alive until unregistration. Complete each accepted request once.
	 * @validation Rejects empty capabilities, missing handlers and duplicate or empty type names.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Distribution")
	static bool RegisterBlueprintModProvider(FName Type, const TArray<EModProviderOperation>& Operations,
	                                         FModBlueprintProviderHandler Handler);

	/// Unregisters a Blueprint provider type, cancelling outstanding calls. Native registrations are unaffected.
	UFUNCTION(BlueprintCallable, Category = "Mod|Distribution")
	static void UnregisterBlueprintModProvider(FName Type);

	/** @brief Binds the game's login event for this local player and instance. An unbound event removes it.
	 * @validation Rejects remote controllers, disabled providers and anonymous access.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Distribution")
	static bool SetModProviderLoginService(APlayerController* Controller, FName Provider,
	                                       FModBlueprintLoginHandler Handler);

	/** @brief Replaces a session with in-memory game credentials.
	 * @validation Rejects remote controllers and delegates policy and token validity to SetSession.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Distribution")
	static bool SetModProviderSession(APlayerController* Controller, FName Provider,
	                                  const FModProviderCredentials& Credentials);

	/// Clears this player's token and cancels previous operations. Returns false for an unavailable identity.
	UFUNCTION(BlueprintCallable, Category = "Mod|Distribution")
	static bool ClearModProviderSession(APlayerController* Controller, FName Provider);

	/// Returns non-secret status for a local or server session. An invalid identity clears Session and returns false.
	UFUNCTION(BlueprintCallable, Category = "Mod|Distribution")
	static bool GetModProviderSession(APlayerController* Controller, FName Provider, FModProviderSession& Session);

private:
	/// Marks this registration as Blueprint-owned so its removal cannot unload an unrelated native type.
	static bool RegisterBlueprintFactory(FName Type, Mod::Distribution::FProviderFactory Factory);
};

/** @brief Blueprint base for an adapter selected in a game's provider section.
 * @details Set Type=Blueprint and ProviderClass to a cooked generated class path.
 * One object serves a configured instance. Each player supplies a separate Context.
 */
UCLASS(Abstract, Blueprintable, MinimalAPI)
class UModDistributionProvider : public UObject
{
	GENERATED_BODY()

public:
	/// Operations implemented by this class. Unsupported operations never enter the Blueprint graph.
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Mod Distribution")
	TArray<EModProviderOperation> Operations;

	/** @brief Handles one provider request on the game thread.
	 * @param Context Credentials are scoped to this player and operation. Never persist them.
	 * @param Request Check Operation to select the appropriate game service.
	 * @param Reply Complete exactly once with the result. Stop work if OnCancelled fires.
	 */
	UFUNCTION(BlueprintNativeEvent, Category = "Mod Distribution")
	void ExecuteRequest(const FModProviderBlueprintContext& Context, const FModProviderRequest& Request,
	                    UModProviderReply* Reply);

	/// Loads a game-supplied class on first use. Invalid or abstract classes leave the route unavailable.
	static TSharedPtr<Mod::Distribution::IProvider> CreateAdapter(FName Instance);
};
