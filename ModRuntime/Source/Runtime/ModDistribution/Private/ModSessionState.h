// Copyright (c) 2026 Nelaric Contributors
/** @file ModSessionState.h
 * @brief Internal game-thread lifetime shared by the dispatcher and player
 * authentication service.
 */
#pragma once

#include "Engine/LocalPlayer.h"
#include "ModProviderSession.h"

/** @brief State is kept only while the originating player, platform account
 * and instance configuration match.
 */
namespace Mod::Distribution::Private
{
struct FSessionRefresh;

/** @brief Creates a failed terminal result without copying provider
 * credentials into the diagnostic.
 * @param Code Stable error category.
 * @param Message Diagnostic suitable for display by the host.
 * @return A failed operation carrying the supplied diagnostic.
 */
FModProviderResult Failure(FName Code, const TCHAR* Message);

/** @brief A single generation of a player or server session. Replacing it
 * revokes outstanding requests.
 */
struct FSessionState : TSharedFromThis<FSessionState>
{
	/// The registered player. A stale player never resolves to the server.
	TWeakObjectPtr<ULocalPlayer> Player;
	/** @brief Instance configuration at creation, including the origin to which
	 * credentials may be sent.
	 */
	FModProviderSettings Route;
	/// Local platform identity used to detect account changes.
	FPlatformUserId PlatformUser = PLATFORMUSERID_NONE;
	/** @brief Engine identity at creation, independent of a game-supplied
	 * account identifier.
	 */
	FString LocalAccount;
	/** @brief Only a server session is created with INDEX_NONE. Expiring a weak
	 * player cannot change this discriminator.
	 */
	int32 LocalUserIndex = INDEX_NONE;
	/// Installed credentials, possibly expired.
	FModProviderCredentials Credentials;
	/// Game-owned mechanism for renewal, if installed.
	FSessionService Service;
	/// Shared login attempt with independently cancellable callers.
	TSharedPtr<FSessionRefresh> Pending;
	/// Outstanding adapter calls detach when the session is replaced.
	FSimpleMulticastDelegate OnRevoked;
	/// Prevents callback reentry from reviving a retired session.
	bool bRevoked = false;

	/** @brief Checks the weak player reference, platform user, account and
	 * current player index.
	 * @return True while the account and its provider remain valid.
	 */
	bool IsCurrent() const;

	/** @brief Builds a request snapshot. Anonymous access suppresses identity
	 * and expired tokens are never sent.
	 * @return Current credentials and routing for one provider call.
	 */
	FProviderContext Context() const;

	/** @brief Joins or starts a game-provided authentication request.
	 * @pre The caller has selected this player and provider. Complete must be
	 * bound.
	 * @failure Reports a missing service or invalid credentials through
	 * Complete.
	 * @param Complete Receives the final outcome once.
	 * @param bInteractive Whether the game may ask the player to sign in.
	 */
	TFunction<void()> Refresh(bool bInteractive, FComplete Complete);

	/** @brief Detaches outstanding requests and cancels login before releasing
	 * credentials.
	 */
	void Revoke();
};

/** @brief Resolves or creates the state for an enabled route.
 * @pre Route was returned by GetProviderSettings.
 * @failure Returns null for a removed player or during module teardown.
 * @param Player Local account owner, or null for a server session.
 * @param Route Resolved provider instance settings.
 * @return Selected session, empty for an invalid route.
 */
TSharedPtr<FSessionState> ResolveSession(ULocalPlayer* Player, const FModProviderSettings& Route);

/** @brief Revokes stale sessions on the game thread, including requests
 * stalled in external code.
 */
void PruneSessions();

/** @brief Releases adapter-bound sessions before the provider implementation
 * unloads.
 * @param Type Registered provider implementation name.
 */
void RevokeSessions(FName Type);

/// Turns off new sessions and releases all callbacks during module shutdown.
void ShutdownSessions();

/// Enables session creation at module startup.
void StartupSessions();
} // namespace Mod::Distribution::Private
