// Copyright (c) 2026 Nelaric Contributors
#include "ModNetwork.h"

#include "ModConvenienceHandshake.h"
#include "ConvenienceWorld.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/NetConnection.h"
#include "Engine/NetDriver.h"
#include "Engine/NetworkDelegates.h"
#include "Engine/PendingNetGame.h"
#include "Engine/World.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/PlayerController.h"
#include "ModExtensionSession.h"
#include "ModExtensionSubsystem.h"
#include "ModLoader.h"
#include "TimerManager.h"

namespace Mod::Convenience
{
namespace
{
DECLARE_MULTICAST_DELEGATE_OneParam(FFailure, const FString&);

struct FNetwork
{
	bool bEnabled = false;
	FFailure Failures;
	TSet<TWeakObjectPtr<UNetConnection>> Admitted;
};

TMap<TWeakObjectPtr<UGameInstance>, TSharedPtr<FNetwork>> Networks;
FDelegateHandle PendingConnectionHandle;
FDelegateHandle PreLogin;
FDelegateHandle PostLogin;
FDelegateHandle Cleanup;
FDelegateHandle Failure;

TSharedPtr<FNetwork> NetworkFor(const UObject* Source, bool bCreate = false)
{
	if (!IsInGameThread() || !IsValid(Source))
	{
		return {};
	}
	auto* Game = Cast<UGameInstance>(const_cast<UObject*>(Source));
	if (!Game && Source->GetWorld())
	{
		Game = Source->GetWorld()->GetGameInstance();
	}
	if (!IsValid(Game))
	{
		return {};
	}
	if (bCreate && !Networks.Contains(Game))
	{
		Networks.Add(Game, MakeShared<FNetwork>());
	}
	return Networks.FindRef(Game);
}

void Notify(const UObject* Context, const FString& Reason)
{
	if (const auto State = NetworkFor(Context))
	{
		State->Failures.Broadcast(Reason);
	}
}

void ConnectionFailed(UWorld* World, UNetDriver* Driver, ENetworkFailure::Type, const FString& Error)
{
	if (!Error.Contains(TEXT("UMF_")))
	{
		return;
	}
	const auto* Context = GEngine && Driver ? GEngine->GetWorldContextFromPendingNetGameNetDriver(Driver) : nullptr;
	if (const auto State = Context ? NetworkFor(Context->OwningGameInstance.Get()) : NetworkFor(World);
	    State && State->bEnabled)
	{
		State->Failures.Broadcast(Error);
	}
}

UModExtensionSubsystem* ReadyWorld(UWorld* World, FString& Error)
{
	auto* Extensions = World ? World->GetSubsystem<UModExtensionSubsystem>() : nullptr;
	if (Extensions && Extensions->IsReady())
	{
		return Extensions;
	}
	// ModEnv auto-prepares only in standalone. An enabled game may already have
	// prepared a custom multiplayer policy; never replace that plan.
	if (Extensions && !World->bIsTearingDown && World->GetNetMode() != NM_Standalone &&
	    Extensions->Prepare({}, Error) && Extensions->IsReady())
	{
		return Extensions;
	}
	if (Error.IsEmpty())
	{
		Error = TEXT("UMF_WORLD_NOT_READY");
	}
	return nullptr;
}

void AddLogin(UPendingNetGame* Connection)
{
	const auto* Context = GEngine ? GEngine->GetWorldContextFromPendingNetGame(Connection) : nullptr;
	UGameInstance* Game = Context ? Context->OwningGameInstance.Get() : nullptr;
	const auto State = NetworkFor(Game);
	if (!State || !State->bEnabled)
	{
		return;
	}
	const auto Manifest = GetManifest(Game);
	if (Manifest.LoginOption.IsEmpty())
	{
		Connection->ConnectionError = TEXT("UMF_NO_LOGIN_IDENTITY");
		Notify(Game, Connection->ConnectionError);
		return;
	}
	Connection->URL.AddOption(*Manifest.LoginOption);
}

void Verify(AGameModeBase* Mode, const FUniqueNetIdRepl& Id, FString& Error)
{
	const auto State = NetworkFor(Mode);
	if (!State || !State->bEnabled || !Error.IsEmpty())
	{
		return;
	}
	UNetDriver* Driver = Mode->GetWorld()->GetNetDriver();
	if (!Driver)
	{
		return;
	}
	// UE's standard PreLogin forwards the connection's PlayerId by reference.
	// Anonymous connections often share an empty ID. Never match them by value.
	UNetConnection* Peer = nullptr;
	for (UNetConnection* Candidate : Driver->ClientConnections)
	{
		if (Candidate && &Candidate->PlayerId == &Id)
		{
			Peer = Candidate;
			break;
		}
	}
	if (!Peer)
	{
		Error = TEXT("UMF_CONNECTION_UNAVAILABLE");
	}
	else if (auto* Extensions = ReadyWorld(Mode->GetWorld(), Error))
	{
		int32 Options = 0;
		Peer->RequestURL.FindChar(TEXT('?'), Options);
		if (Extension::FModNetworkHandshake::VerifyLogin(*Extensions, Peer->RequestURL.Mid(FMath::Max(Options, 0)),
		                                                 Error))
		{
			State->Admitted.Add(Peer);
			return;
		}
	}
	Notify(Mode, Error);
}

void BeginPlanCheck(AGameModeBase* Mode, APlayerController* Player)
{
	const auto State = NetworkFor(Mode);
	auto* Connection = Player ? Player->GetNetConnection() : nullptr;
	if (!State || !Connection || !State->Admitted.Remove(Connection))
	{
		return;
	}
	FActorSpawnParameters Params;
	Params.Owner = Player;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	const FModManifest Manifest = GetManifest(Mode);
	auto* Challenge = Mode->GetWorld()->SpawnActor<AModConvenienceHandshake>(Params);
	if (!Challenge || Manifest.GameplayDigest.IsEmpty())
	{
		if (Challenge)
		{
			Challenge->Destroy();
		}
		Connection->Close();
		Notify(Mode, TEXT("UMF_PLAN_UNAVAILABLE"));
		return;
	}
	Challenge->Start(Manifest.Map, Manifest.GameplayDigest);
}
} // namespace

void StartNetworking()
{
	PendingConnectionHandle = FNetDelegates::OnPendingNetGameConnectionCreated.AddStatic(&AddLogin);
	PreLogin = FGameModeEvents::OnGameModePreLoginEvent().AddStatic(&Verify);
	PostLogin = FGameModeEvents::OnGameModePostLoginEvent().AddStatic(&BeginPlanCheck);
	Cleanup = FWorldDelegates::OnWorldCleanup.AddLambda(
	    [](UWorld*, bool, bool)
	    {
		    for (auto It = Networks.CreateIterator(); It; ++It)
		    {
			    if (!It.Key().IsValid())
			    {
				    It.RemoveCurrent();
				    continue;
			    }
			    for (auto Peer = It.Value()->Admitted.CreateIterator(); Peer; ++Peer)
			    {
				    if (!Peer->IsValid())
				    {
					    Peer.RemoveCurrent();
				    }
			    }
		    }
	    });
}

void StopNetworking()
{
	if (GEngine && Failure.IsValid())
	{
		GEngine->OnNetworkFailure().Remove(Failure);
	}
	FNetDelegates::OnPendingNetGameConnectionCreated.Remove(PendingConnectionHandle);
	FGameModeEvents::OnGameModePreLoginEvent().Remove(PreLogin);
	FGameModeEvents::OnGameModePostLoginEvent().Remove(PostLogin);
	FWorldDelegates::OnWorldCleanup.Remove(Cleanup);
	Networks.Reset();
}
} // namespace Mod::Convenience

namespace Mod
{
bool EnableNetworkHandshake(const UObject* Context)
{
	if (auto State = Convenience::NetworkFor(Context, true))
	{
		if (GEngine && !Convenience::Failure.IsValid())
		{
			Convenience::Failure = GEngine->OnNetworkFailure().AddStatic(&Convenience::ConnectionFailed);
		}
		State->bEnabled = true;
		return true;
	}
	return false;
}

void DisableNetworkHandshake(const UObject* Context)
{
	if (auto State = Convenience::NetworkFor(Context))
	{
		State->bEnabled = false;
	}
}

FModManifest GetManifest(const UObject* Context)
{
	FModManifest Result;
	if (IsInGameThread() && IsValid(Context))
	{
		UWorld* World = Context->GetWorld();
		auto* Extensions = World ? World->GetSubsystem<UModExtensionSubsystem>() : nullptr;
		Result.LoginOption = Extension::FModNetworkHandshake::MakeLoginOption(Extensions);
		if (Extensions && Extensions->IsReady())
		{
			Result.Map = UWorld::RemovePIEPrefix(World->GetOutermost()->GetName());
			const auto State = Convenience::StateFor(World);
			Result.GameplayDigest = State ? State->GameplayDigest : Extensions->GetGameplayDigest();
			Result.Packages = Extensions->GetPackageRevisions();
		}
	}
	return Result;
}

FCompatibilityResult CheckCompatibility(const UObject* Context, const FModManifest& Remote)
{
	auto* World = IsInGameThread() && IsValid(Context) ? Context->GetWorld() : nullptr;
	auto* Extensions = World ? World->GetSubsystem<UModExtensionSubsystem>() : nullptr;
	FString Error;
	if (!Extensions || !Extensions->IsReady())
	{
		return {TEXT("UMF_WORLD_NOT_READY")};
	}
	if (!Extension::FModNetworkHandshake::VerifyLogin(*Extensions, TEXT("?") + Remote.LoginOption, Error))
	{
		return {Error};
	}
	if (!Remote.Map.IsEmpty() && Remote.Map != UWorld::RemovePIEPrefix(World->GetOutermost()->GetName()))
	{
		return {TEXT("UMF_SERVER_MAP_MISMATCH")};
	}
	if (!Remote.GameplayDigest.IsEmpty() && GetManifest(Context).GameplayDigest != Remote.GameplayDigest)
	{
		return {TEXT("UMF_PLAN_MISMATCH")};
	}
	return {};
}

FDelegateHandle OnCompatibilityFailed(const UObject* Context, TFunction<void(const FString&)> Callback)
{
	if (auto State = Convenience::NetworkFor(Context, true); State && Callback)
	{
		return State->Failures.AddLambda([Fn = MoveTemp(Callback)](const FString& Failure) { Fn(Failure); });
	}
	return {};
}

void RemoveCompatibilityListener(const UObject* Context, FDelegateHandle Handle)
{
	if (auto State = Convenience::NetworkFor(Context))
	{
		State->Failures.Remove(Handle);
	}
}
} // namespace Mod

AModConvenienceHandshake::AModConvenienceHandshake()
{
	bReplicates = true;
	bOnlyRelevantToOwner = true;
}

void AModConvenienceHandshake::Start(const FString& Map, const FString& Digest)
{
	Expected = Digest;
	const auto* Driver = GetWorld()->GetNetDriver();
	const float Limit = Driver && Driver->ConnectionTimeout > 0.f ? Driver->ConnectionTimeout : 60.f;
	GetWorldTimerManager().SetTimer(Deadline, this, &AModConvenienceHandshake::Expired, Limit);
	ClientCheck(Map, Digest);
}

void AModConvenienceHandshake::ClientCheck_Implementation(const FString& Map, const FString& Digest)
{
	FString Error;
	UWorld* World = GetWorld();
	auto* Extensions = Mod::Convenience::ReadyWorld(World, Error);
	const auto Local = Mod::GetManifest(World);
	if (Extensions && Local.Map == Map && !Digest.IsEmpty() && Local.GameplayDigest == Digest)
	{
		ServerReply(Local.GameplayDigest);
		return;
	}
	ServerReply(FString());
	Mod::Convenience::Notify(this, Error.IsEmpty() ? TEXT("UMF_PLAN_MISMATCH") : Error);
}

void AModConvenienceHandshake::ServerReply_Implementation(const FString& Digest)
{
	if (Expected.IsEmpty() || Digest != Expected)
	{
		Reject(TEXT("UMF_PLAN_MISMATCH"));
		return;
	}
	GetWorldTimerManager().ClearTimer(Deadline);
	Destroy();
}

void AModConvenienceHandshake::Expired()
{
	Reject(TEXT("UMF_PLAN_TIMEOUT"));
}

void AModConvenienceHandshake::Reject(const FString& Reason)
{
	GetWorldTimerManager().ClearTimer(Deadline);
	if (auto* Player = Cast<APlayerController>(GetOwner()))
	{
		if (UNetConnection* Connection = Player->GetNetConnection())
		{
			Connection->Close();
		}
	}
	Mod::Convenience::Notify(this, Reason);
	Destroy();
}
