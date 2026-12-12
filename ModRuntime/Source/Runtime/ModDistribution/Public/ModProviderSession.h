// Copyright (c) 2026 Nelaric Contributors
/** @file ModProviderSession.h
 * @brief Game-owned authentication hooks and in-memory sessions scoped to a
 * player and provider instance.
 * @details All calls run on the game thread. A null player selects an
 * independent server session.
 */
#pragma once

#include "ModDistributionSettings.h"
#include "ModProvider.h"
#include "ModProviderSession.generated.h"

/** @brief Credentials supplied by a game login flow. The framework never
 * serializes them to configuration or saves.
 */
USTRUCT(BlueprintType)
struct MODDISTRIBUTION_API FModProviderCredentials
{
	GENERATED_BODY()

	/// Account associated with the token, if known.
	UPROPERTY(Transient, BlueprintReadWrite, Category = "Mod Distribution")
	FString AccountId;

	/// Opaque provider token. Do not log this value.
	UPROPERTY(Transient, BlueprintReadWrite, Category = "Mod Distribution")
	FString AccessToken;

	/// UTC expiry. The zero timestamp means no known expiry.
	UPROPERTY(Transient, BlueprintReadWrite, Category = "Mod Distribution")
	FDateTime ExpiresAt = FDateTime::MinValue();
};

/** @brief Public session status. An adapter's ambient authorization is
 * independent of the game's token.
 */
USTRUCT(BlueprintType)
struct MODDISTRIBUTION_API FModProviderSession
{
	GENERATED_BODY()

	/// Resolved instance name.
	UPROPERTY(BlueprintReadOnly, Category = "Mod Distribution")
	FName Provider;

	/// Effective login policy for this instance.
	UPROPERTY(BlueprintReadOnly, Category = "Mod Distribution")
	EModProviderLoginMode LoginMode = EModProviderLoginMode::Auto;

	/// Current account identifier, empty for anonymous access.
	UPROPERTY(BlueprintReadOnly, Category = "Mod Distribution")
	FString AccountId;

	/// Player slot, or INDEX_NONE for a server or anonymous request.
	UPROPERTY(BlueprintReadOnly, Category = "Mod Distribution")
	int32 LocalUserIndex = INDEX_NONE;

	/// True while a game-provided token is available and unexpired.
	UPROPERTY(BlueprintReadOnly, Category = "Mod Distribution")
	bool bHasAccessToken = false;

	/// True when the game installed a refresh service for this session.
	UPROPERTY(BlueprintReadOnly, Category = "Mod Distribution")
	bool bCanRefresh = false;

	/// UTC expiry of the stored token. Zero means unspecified.
	UPROPERTY(BlueprintReadOnly, Category = "Mod Distribution")
	FDateTime ExpiresAt = FDateTime::MinValue();
};

/// Games retain ownership of login UI and long-lived refresh credentials.
namespace Mod::Distribution
{
/** @brief Return fresh credentials on success, or an error and optional
 * action URL on failure.
 */
using FSessionComplete = TFunction<void(FModProviderCredentials, FModProviderResult)>;

/** @brief Supplies or renews credentials for one player and provider.
 * @pre Copy borrowed inputs before returning. Only an explicitly requested
 * refresh may open UI.
 * @post Invoke the completion once on the game thread. Return an optional
 * cancel action.
 * @details The bool argument is true for an explicit refresh and false for
 * a silent renewal.
 */
using FSessionService = TFunction<TFunction<void()>(ULocalPlayer*, const FProviderContext&, bool, FSessionComplete)>;

/** @brief Installs a game login service. An empty callable removes it.
 * @validation Rejects invalid players, disabled routes and anonymous
 * instances.
 * @post Replacing a service retires pending renewals and leaves installed
 * credentials intact.
 * @param Player Local account owner, or null for a server session.
 * @param Provider Configured distribution instance name.
 * @param Service Game-owned authentication callback.
 */
MODDISTRIBUTION_API bool SetSessionService(ULocalPlayer* Player, FName Provider, FSessionService Service);

/** @brief Installs credentials for one player without persisting them.
 * @validation Rejects invalid players, disabled or anonymous instances and
 * empty or expired tokens.
 * @post Superseded requests cannot deliver results under the replacement
 * identity.
 * @param Credentials Account credentials held only for the session.
 * @param Player Local account owner, or null for a server session.
 * @param Provider Configured distribution instance name.
 */
MODDISTRIBUTION_API bool SetSession(ULocalPlayer* Player, FName Provider, const FModProviderCredentials& Credentials);

/** @brief Signs out the game session, retaining its login service.
 * @validation Returns false for an invalid player or unavailable route.
 * @post Cancels operations tied to the old credentials. Auto may still use
 * ambient platform authorization.
 * @param Player Local account owner, or null for a server session.
 * @param Provider Configured distribution instance name.
 */
MODDISTRIBUTION_API bool ClearSession(ULocalPlayer* Player, FName Provider);

/** @brief Queries the effective player identity and token status without
 * exposing credentials.
 * @failure Returns false and clears OutSession for an invalid player or
 * unavailable route.
 * @param OutSession Receives the current account and expiry status.
 * @param Player Local account owner, or null for a server session.
 * @param Provider Configured distribution instance name.
 */
MODDISTRIBUTION_API bool GetSession(ULocalPlayer* Player, FName Provider, FModProviderSession& OutSession);

/** @brief Invokes the game's login service, allowing user interaction.
 * @pre Provide a completion callback on the game thread.
 * @validation Checks the route, player and returned credentials. Concurrent
 * renewals share the active service call.
 * @post Delivers one result, possibly inline. The optional cancel action
 * withdraws just this caller.
 * @param Complete Receives the final outcome once.
 * @param Player Local account owner, or null for a server session.
 * @param Provider Configured distribution instance name.
 */
MODDISTRIBUTION_API TFunction<void()> RefreshSession(ULocalPlayer* Player, FName Provider, FComplete Complete);
} // namespace Mod::Distribution
