// Copyright (c) 2026 Nelaric Contributors
/** @file ModProviderSession.cpp
 * @brief Owns per-player authentication, coalesces renewals and revokes
 * stale game-thread callbacks.
 */
#include "ModProviderSession.h"

#include "Engine/LocalPlayer.h"
#include "GameFramework/OnlineReplStructs.h"
#include "ModSessionState.h"

namespace Mod::Distribution::Private
{
namespace
{
TArray<TSharedPtr<FSessionState>> Sessions;
bool bAcceptSessions = false;

FString LocalAccountId(const ULocalPlayer& Player)
{
	const FUniqueNetIdRepl Id = Player.GetPreferredUniqueNetId();
	return Id.IsValid() ? Id.ToString() : FString();
}

bool HasValidToken(const FModProviderCredentials& Credentials)
{
	return !Credentials.AccessToken.IsEmpty() &&
	       (Credentials.ExpiresAt == FDateTime::MinValue() || Credentials.ExpiresAt > FDateTime::UtcNow());
}

bool SameRoute(const FModProviderSettings& A, const FModProviderSettings& B)
{
	return A.Type == B.Type && A.LoginMode == B.LoginMode && A.BaseUrl.Equals(B.BaseUrl, ESearchCase::CaseSensitive) &&
	       A.GameId.Equals(B.GameId, ESearchCase::CaseSensitive);
}

TSharedPtr<FSessionState> NewSession(ULocalPlayer* Player, const FModProviderSettings& Route)
{
	TSharedPtr<FSessionState> Session = MakeShared<FSessionState>();
	Session->Route = Route;
	if (Player)
	{
		Session->Player = Player;
		Session->LocalUserIndex = Player->GetLocalPlayerIndex();
		Session->PlatformUser = Player->GetPlatformUserId();
		Session->LocalAccount = LocalAccountId(*Player);
	}
	Sessions.Add(Session);
	return Session;
}
} // namespace

FModProviderResult Failure(FName Code, const TCHAR* Message)
{
	FModProviderResult Result;
	Result.ErrorCode = Code;
	Result.Error = Message;
	return Result;
}

/** @brief One external login call. Withdrawing one listener must not cancel
 * other callers' renewals.
 */
struct FSessionRefresh
{
	TArray<TSharedPtr<FComplete>> Listeners;
	TFunction<void()> Cancel;
	bool bCancelled = false;

	void Deliver(const FModProviderResult& Result)
	{
		for (const TSharedPtr<FComplete>& Listener : Listeners)
		{
			(*Listener)(Result);
		}
		Listeners.Reset();
	}

	void Abort()
	{
		bCancelled = true;
		if (Cancel)
		{
			Cancel();
		}
		Deliver(Failure(TEXT("Cancelled"), TEXT("The provider session refresh was cancelled.")));
	}
};

bool FSessionState::IsCurrent() const
{
	if (bRevoked)
	{
		return false;
	}
	if (LocalUserIndex == INDEX_NONE)
	{
		return true;
	}
	const ULocalPlayer* Local = Player.Get();
	return Local && Local->GetLocalPlayerIndex() == LocalUserIndex && Local->GetPlatformUserId() == PlatformUser &&
	       LocalAccountId(*Local).Equals(LocalAccount, ESearchCase::CaseSensitive);
}

FProviderContext FSessionState::Context() const
{
	FProviderContext Result;
	Result.Provider = Route.Provider;
	Result.Section = Route.Section;
	if (Route.LoginMode != EModProviderLoginMode::Anonymous)
	{
		Result.LocalUserIndex = LocalUserIndex;
		Result.AccountId = Credentials.AccountId.IsEmpty() ? LocalAccount : Credentials.AccountId;
		if (HasValidToken(Credentials))
		{
			Result.AccessToken = Credentials.AccessToken;
		}
	}
	return Result;
}

static void FinishRefresh(const TSharedPtr<FSessionState>& Session, const TSharedPtr<FSessionRefresh>& Attempt,
                          FModProviderCredentials Credentials, FModProviderResult Result)
{
	if (!Session || !Attempt || Session->Pending != Attempt)
	{
		return;
	}
	Session->Pending.Reset();
	if (!Session->IsCurrent())
	{
		Result = Failure(TEXT("SessionChanged"), TEXT("The local player changed during login."));
	}
	else if (Result.bSuccess)
	{
		if (!HasValidToken(Credentials))
		{
			Result = Failure(TEXT("LoginRequired"), TEXT("The login service returned no usable access token."));
		}
		else if (!Session->Credentials.AccountId.IsEmpty() && !Credentials.AccountId.IsEmpty() &&
		         !Session->Credentials.AccountId.Equals(Credentials.AccountId, ESearchCase::CaseSensitive))
		{
			// A renewal may not silently switch the account of requests already in progress.
			Result = Failure(TEXT("SessionChanged"), TEXT("Clear the previous session before changing accounts."));
		}
		else
		{
			if (Credentials.AccountId.IsEmpty())
			{
				Credentials.AccountId = Session->Credentials.AccountId;
			}
			Session->Credentials = MoveTemp(Credentials);
		}
	}
	Attempt->Deliver(Result);
}

TFunction<void()> FSessionState::Refresh(bool bInteractive, FComplete Complete)
{
	if (!IsCurrent() || !Service)
	{
		Complete(Failure(TEXT("LoginRequired"), TEXT("No login service is available for this session.")));
		return {};
	}

	const bool bStart = !Pending;
	if (bStart)
	{
		Pending = MakeShared<FSessionRefresh>();
	}

	const TSharedPtr<FSessionRefresh> Attempt = Pending;
	const TSharedPtr<FComplete> Listener = MakeShared<FComplete>(MoveTemp(Complete));
	Attempt->Listeners.Add(Listener);
	const TWeakPtr<FSessionState> WeakSession = AsShared();
	const TWeakPtr<FSessionRefresh> WeakAttempt = Attempt;
	if (bStart)
	{
		// Game code may finish, replace the session or revoke its own registration before returning.
		FSessionService Start = Service;
		TFunction<void()> Stop =
		    Start(Player.Get(), Context(), bInteractive,
		          [WeakSession, WeakAttempt](FModProviderCredentials Credentials, FModProviderResult Result)
		          { FinishRefresh(WeakSession.Pin(), WeakAttempt.Pin(), MoveTemp(Credentials), MoveTemp(Result)); });
		if (Pending != Attempt)
		{
			if (Attempt->bCancelled && Stop)
			{
				Stop();
			}
			return {};
		}
		Attempt->Cancel = MoveTemp(Stop);
	}

	const TWeakPtr<FComplete> WeakListener = Listener;
	return [WeakSession, WeakAttempt, WeakListener]()
	{
		const TSharedPtr<FSessionState> Session = WeakSession.Pin();
		const TSharedPtr<FSessionRefresh> Active = WeakAttempt.Pin();
		const TSharedPtr<FComplete> Callback = WeakListener.Pin();
		if (!Session || !Active || Session->Pending != Active || !Active->Listeners.RemoveSingle(Callback))
		{
			return;
		}
		if (Active->Listeners.IsEmpty())
		{
			Session->Pending.Reset();
			Active->Abort();
		}
		(*Callback)(Failure(TEXT("Cancelled"), TEXT("The provider session refresh was cancelled.")));
	};
}

void FSessionState::Revoke()
{
	if (bRevoked)
	{
		return;
	}
	bRevoked = true;
	Sessions.RemoveSingleSwap(AsShared());
	Credentials = {};
	Service = nullptr;
	TSharedPtr<FSessionRefresh> Attempt = MoveTemp(Pending);
	OnRevoked.Broadcast();
	OnRevoked.Clear();
	if (Attempt)
	{
		Attempt->Abort();
	}
}

TSharedPtr<FSessionState> ResolveSession(ULocalPlayer* Player, const FModProviderSettings& Route)
{
	if (!bAcceptSessions || (Player && (!IsValid(Player) || Player->GetLocalPlayerIndex() == INDEX_NONE)))
	{
		return nullptr;
	}

	const TSharedPtr<FSessionState>* Found = Sessions.FindByPredicate(
	    [Player, &Route](const TSharedPtr<FSessionState>& Session)
	    {
		    const bool bServer = Session->LocalUserIndex == INDEX_NONE;
		    return Session->Route.Provider == Route.Provider && bServer == (Player == nullptr) &&
		           Session->Player.Get() == Player;
	    });
	if (!Found)
	{
		return NewSession(Player, Route);
	}

	const TSharedPtr<FSessionState> Previous = *Found;
	if (Previous->IsCurrent() && SameRoute(Previous->Route, Route))
	{
		return Previous;
	}

	// Publish the new session before revocation invokes callers that may synchronously resolve it.
	const TSharedPtr<FSessionState> Replacement = NewSession(Player, Route);
	Previous->Revoke();
	return Replacement->IsCurrent() ? Replacement : nullptr;
}

static TSharedPtr<FSessionState> FindSession(ULocalPlayer* Player, FName Provider)
{
	FModProviderSettings Route;
	return GetProviderSettings(Provider, Route) ? ResolveSession(Player, Route) : nullptr;
}

static bool ReplaceCredentials(ULocalPlayer* Player, FName Provider, const FModProviderCredentials& Credentials)
{
	const TSharedPtr<FSessionState> Previous = FindSession(Player, Provider);
	if (!Previous || Previous->Route.LoginMode == EModProviderLoginMode::Anonymous)
	{
		return false;
	}
	const TSharedPtr<FSessionState> Replacement = NewSession(Player, Previous->Route);
	Replacement->Credentials = Credentials;
	Replacement->Service = MoveTemp(Previous->Service);
	Previous->Revoke();
	return Replacement->IsCurrent();
}

void PruneSessions()
{
	const auto Snapshot = Sessions;
	for (const TSharedPtr<FSessionState>& Session : Snapshot)
	{
		if (!Session->IsCurrent())
		{
			Session->Revoke();
		}
	}
}

void RevokeSessions(FName Type)
{
	const auto Snapshot = Sessions;
	for (const TSharedPtr<FSessionState>& Session : Snapshot)
	{
		if (Session->Route.Type == Type)
		{
			Session->Revoke();
		}
	}
}

void StartupSessions()
{
	bAcceptSessions = true;
}

void ShutdownSessions()
{
	bAcceptSessions = false;
	const auto Snapshot = Sessions;
	for (const TSharedPtr<FSessionState>& Session : Snapshot)
	{
		Session->Revoke();
	}
}
} // namespace Mod::Distribution::Private

namespace Mod::Distribution
{
bool SetSessionService(ULocalPlayer* Player, FName Provider, FSessionService Service)
{
	const TSharedPtr<Private::FSessionState> Session = Private::FindSession(Player, Provider);
	if (!Session || Session->Route.LoginMode == EModProviderLoginMode::Anonymous)
	{
		return false;
	}

	Session->Service = MoveTemp(Service);
	if (TSharedPtr<Private::FSessionRefresh> Attempt = MoveTemp(Session->Pending))
	{
		Attempt->Abort();
	}
	return true;
}

bool SetSession(ULocalPlayer* Player, FName Provider, const FModProviderCredentials& Credentials)
{
	return Private::HasValidToken(Credentials) && Private::ReplaceCredentials(Player, Provider, Credentials);
}

bool ClearSession(ULocalPlayer* Player, FName Provider)
{
	return Private::ReplaceCredentials(Player, Provider, {});
}

bool GetSession(ULocalPlayer* Player, FName Provider, FModProviderSession& OutSession)
{
	OutSession = {};
	const TSharedPtr<Private::FSessionState> Session = Private::FindSession(Player, Provider);
	if (!Session)
	{
		return false;
	}

	const FProviderContext Context = Session->Context();
	OutSession.Provider = Context.Provider;
	OutSession.LoginMode = Session->Route.LoginMode;
	OutSession.AccountId = Context.AccountId;
	OutSession.LocalUserIndex = Context.LocalUserIndex;
	OutSession.bHasAccessToken = !Context.AccessToken.IsEmpty();
	OutSession.bCanRefresh = !!Session->Service;
	OutSession.ExpiresAt = Session->Credentials.ExpiresAt;
	return true;
}

TFunction<void()> RefreshSession(ULocalPlayer* Player, FName Provider, FComplete Complete)
{
	if (!Complete)
	{
		return {};
	}
	const TSharedPtr<Private::FSessionState> Session = Private::FindSession(Player, Provider);
	if (!Session)
	{
		Complete(Private::Failure(TEXT("Unavailable"), TEXT("The provider or local player is unavailable.")));
		return {};
	}
	return Session->Refresh(true, MoveTemp(Complete));
}
} // namespace Mod::Distribution
