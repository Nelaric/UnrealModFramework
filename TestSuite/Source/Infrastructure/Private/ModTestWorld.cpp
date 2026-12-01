// Copyright (c) 2026 Nelaric Contributors
#include "ModTestWorld.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "ModExtensionSubsystem.h"

namespace Mod::Tests
{
FTestWorld::FTestWorld(bool bWithGameInstance)
{
	if (bWithGameInstance)
	{
		GameInstance.Reset(NewObject<UGameInstance>(GEngine));
		GameInstance->InitializeStandalone();
		World = GameInstance->GetWorld();
	}
	else
	{
		World = UWorld::CreateWorld(EWorldType::Game, false);
	}
}

FTestWorld::~FTestWorld()
{
	Close();
}

UWorld& FTestWorld::Get() const
{
	check(World);
	return *World;
}

UGameInstance* FTestWorld::GetGameInstance() const
{
	return GameInstance.Get();
}

void FTestWorld::Tick() const
{
	Get().Tick(LEVELTICK_All, 1.0f / 60.0f);
}

void FTestWorld::Close()
{
	if (!World)
	{
		return;
	}
	if (auto* Extensions = World->GetSubsystem<UModExtensionSubsystem>())
	{
		Extensions->Stop();
	}
	if (GameInstance.IsValid())
	{
		GameInstance->Shutdown();
		GEngine->DestroyWorldContext(World);
	}
	World->DestroyWorld(false);
	World = nullptr;
	GameInstance.Reset();
}
} // namespace Mod::Tests

#endif
