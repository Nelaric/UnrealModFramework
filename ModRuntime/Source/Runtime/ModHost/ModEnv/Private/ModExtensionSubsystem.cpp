// Copyright (c) 2026 Nelaric Contributors
// Owns the engine callbacks and public lifecycle entry points for each World.
#include "ModExtensionSubsystem.h"

#include "Engine/Level.h"
#include "Engine/World.h"
#include "Misc/ConfigCacheIni.h"
#include "ModGameConfig.h"
#include "Misc/ScopeExit.h"
#include "ModExtensionWorld.h"
#include "ModInstance.h"
#include "ModLoader.h"

DEFINE_LOG_CATEGORY(LogModExtensionHost);

using namespace Mod::Extension;
using Mod::API::EError;
using FWorldState = FModExtensionWorld;
using EPhase = FWorldState::EPhase;

namespace
{
uint64 LastWorldId = 0;

} // namespace

bool UModExtensionSubsystem::DoesSupportWorldType(EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE || WorldType == EWorldType::GamePreview;
}

void UModExtensionSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	State = MakeShared<FWorldState>(*GetWorld(), ++LastWorldId);
	TickHandle = FWorldDelegates::OnWorldTickStart.AddUObject(this, &UModExtensionSubsystem::OnWorldTickStart);
	TearDownHandle = FWorldDelegates::OnWorldBeginTearDown.AddUObject(this, &UModExtensionSubsystem::OnWorldTearDown);
	LevelRemovedHandle =
	    FWorldDelegates::LevelRemovedFromWorld.AddUObject(this, &UModExtensionSubsystem::OnLevelRemoved);
}

void UModExtensionSubsystem::Deinitialize()
{
	FWorldDelegates::OnWorldBeginTearDown.Remove(TearDownHandle);
	FWorldDelegates::OnWorldTickStart.Remove(TickHandle);
	FWorldDelegates::LevelRemovedFromWorld.Remove(LevelRemovedHandle);
	Stop();
	State.Reset();
	Super::Deinitialize();
}

void UModExtensionSubsystem::OnWorldTearDown(UWorld* World)
{
	if (World == GetWorld())
	{
		Stop();
	}
}

void UModExtensionSubsystem::OnWorldBeginPlay(UWorld& World)
{
	Super::OnWorldBeginPlay(World);
	TryAutomaticPreparation(World);
}

void UModExtensionSubsystem::TryAutomaticPreparation(UWorld& World)
{
	if (State && State->Phase == EPhase::New && World.GetGameInstance() && World.GetNetMode() == NM_Standalone &&
	    !World.bIsTearingDown && GConfig &&
	    GConfig->GetBoolOrDefault(TEXT("ModLoader"), TEXT("bPrepareWorldAtStartup"), true, Mod::GameModIni()))
	{
		// Wait until the loader has published the selected content. The
		// next World tick runs outside the loader's multicast notification.
		bAwaitingStartup = Mod::Loader::IModLoaderModule::Get().GetContentPreparationProgress().IsSessionPending();
		if (bAwaitingStartup)
		{
			return;
		}
		FString Error;
		const auto WorldState = State;
		if (!WorldState->Prepare({}, Error))
		{
			UE_LOG(LogModExtensionHost, Error, TEXT("Could not automatically prepare World extensions: %s"), *Error);
		}
	}
}

void UModExtensionSubsystem::OnWorldTickStart(UWorld* World, ELevelTick, float)
{
	if (!World || World != GetWorld())
	{
		return;
	}
	if (bAwaitingStartup && Mod::Loader::IModLoaderModule::Get().HasCompletedStartup() &&
	    !Mod::Loader::IModLoaderModule::Get().GetContentPreparationProgress().IsSessionPending())
	{
		bAwaitingStartup = false;
		TryAutomaticPreparation(*World);
	}
	if (!IsReady() || State->DispatchDepth != 0)
	{
		return;
	}
	const auto WorldState = State;
	if (Mod::Loader::IModLoaderModule::Get().IsRestartRequired())
	{
		WorldState->Fail(EError::BindingExpired, TEXT("The Mod runtime requires a process restart."), true);
		return;
	}
	FString Error;
	if (!WorldState->ValidateServices(Error))
	{
		WorldState->Fail(EError::BindingExpired, MoveTemp(Error));
		return;
	}
	WorldState->DispatchQueuedEvents();
}

bool UModExtensionSubsystem::GetCallerGrants(const UModInstance& Owner, TOptional<TSet<FName>>& Grants) const
{
	if (!State || (State->Phase != EPhase::Preparing && State->Phase != EPhase::Ready) || !State->Owns(Owner))
	{
		return false;
	}
	Grants = State->GetGrantRestriction(Owner.GetModId());
	return true;
}

void UModExtensionSubsystem::OnLevelRemoved(ULevel* Level, UWorld* World)
{
	if (!Level || World != GetWorld() || !State)
	{
		return;
	}
	TArray<FName> Removed;
	for (const auto& [Id, Anchor] : State->Anchors)
	{
		if (Anchor.Level.Get() == Level)
		{
			Removed.Add(Id);
		}
	}
	for (const FName Id : Removed)
	{
		RemoveAnchor(Id, *Level);
	}
}

bool UModExtensionSubsystem::Prepare(FWorldPolicy Policy, FString& OutError)
{
	if (!IsInGameThread() || !State || State->Phase != EPhase::New || GetWorld()->bIsTearingDown)
	{
		OutError = TEXT("The World cannot start extension preparation.");
		return false;
	}
	if (Mod::Loader::IModLoaderModule::Get().GetContentPreparationProgress().IsSessionPending())
	{
		OutError = TEXT("The selected Mod assets are still being prepared.");
		return false;
	}
	bAwaitingStartup = false;
	const auto WorldState = State;
	return WorldState->Prepare(MoveTemp(Policy), OutError);
}

bool UModExtensionSubsystem::IsReady() const
{
	return IsInGameThread() && State && State->Phase == EPhase::Ready && !GetWorld()->bIsTearingDown;
}

bool UModExtensionSubsystem::MatchesGameplayDigest(const FString& Digest) const
{
	return IsReady() && !Digest.IsEmpty() && State->GameplayDigest == Digest;
}

FString UModExtensionSubsystem::GetGameplayDigest() const
{
	return IsReady() ? State->GameplayDigest : FString();
}

TMap<FString, FString> UModExtensionSubsystem::GetPackageRevisions() const
{
	TMap<FString, FString> Revisions;
	if (IsReady())
	{
		for (const auto& Mod : State->Mods)
		{
			Revisions.Add(Mod.Package->ModId, Mod.GetRevision());
		}
	}
	return Revisions;
}

FWorldFailure UModExtensionSubsystem::GetFailure() const
{
	return IsInGameThread() && State ? State->Failure : FWorldFailure{};
}

void UModExtensionSubsystem::SetFailureHandler(FOnWorldFailure Handler)
{
	if (IsInGameThread() && State && State->Phase != EPhase::Closed)
	{
		State->FailureHandler = MoveTemp(Handler);
	}
}

void UModExtensionSubsystem::Stop()
{
	if (IsInGameThread() && State)
	{
		bAwaitingStartup = false;
		const auto WorldState = State;
		WorldState->Stop();
	}
}
