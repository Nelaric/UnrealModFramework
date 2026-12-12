// Copyright (c) 2026 Nelaric Contributors
/** @file ModSessionState.h
 * @brief Internal game-thread lifetime shared by the dispatcher and player authentication service.
 */
#pragma once

#include "Engine/LocalPlayer.h"
#include "ModProviderSession.h"

/// State is kept only while the originating player, platform account and instance configuration match.
namespace Mod::Distribution::Private
{
struct FSessionRefresh;

/// Creates a failed terminal result without copying provider credentials into the diagnostic.
FModProviderResult Failure(FName Code, const TCHAR* Message);

/// A single generation of a player or server session. Replacing it revokes outstanding requests.
struct FSessionState : TSharedFromThis<FSessionState>
{
	/// The registered player. A stale player never resolves to the server.
	TWeakObjectPtr<ULocalPlayer> Player;
	/// Instance configuration at creation, including the origin to which credentials may be sent.
	FModProviderSettings Route;
	/// Local platform identity used to detect account changes.
	FPlatformUserId PlatformUser = PLATFORMUSERID_NONE;
	/// Engine identity at creation, independent of a game-supplied account identifier.
	FString LocalAccount;
	/// Only a server session is created with INDEX_NONE. Expiring a weak player cannot change this discriminator.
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

	/// Checks the weak player reference, platform user, account and current player index.
	bool IsCurrent() const;

	/// Builds a request snapshot. Anonymous access suppresses identity and expired tokens are never sent.
	FProviderContext Context() const;

	/** @brief Joins or starts a game-provided authentication request.
	 * @pre The caller has selected this player and provider. Complete must be bound.
	 * @failure Reports a missing service or invalid credentials through Complete.
	 */
	TFunction<void()> Refresh(bool bInteractive, FComplete Complete);

	/// Detaches outstanding requests and cancels login before releasing credentials.
	void Revoke();
};

/** @brief Resolves or creates the state for an enabled route.
 * @pre Route was returned by GetProviderSettings.
 * @failure Returns null for a removed player or during module teardown.
 */
TSharedPtr<FSessionState> ResolveSession(ULocalPlayer* Player, const FModProviderSettings& Route);

/// Revokes stale sessions on the game thread, including requests stalled in external code.
void PruneSessions();

/// Releases adapter-bound sessions before the provider implementation unloads.
void RevokeSessions(FName Type);

/// Turns off new sessions and releases all callbacks during module shutdown.
void ShutdownSessions();

/// Enables session creation at module startup.
void StartupSessions();
} // namespace Mod::Distribution::Private
