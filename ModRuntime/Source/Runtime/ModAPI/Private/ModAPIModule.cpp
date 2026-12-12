// Copyright (c) 2026 Nelaric Contributors
#include "ModAPIModule.h"
#include "CoreGlobals.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "ModAPIHostSubsystem.h"
#include "ModExtensionSubsystem.h"

/// Resolves services without retaining references between play sessions.
class FModAPIModule final : public IModAPIModule
{
public:
	void StartupModule() override
	{
		// Explicit loads can precede the plugin's normal startup phase.
		FModuleManager::LoadModuleChecked<IModuleInterface>(TEXT("ModAPICore"));
		FModuleManager::LoadModuleChecked<IModuleInterface>(TEXT("ModEnv"));
	}

	bool SupportsDynamicReloading() override
	{
		return false;
	}

	Mod::API::FRegistry* FindRegistry(UGameInstance& Game) const override
	{
		check(IsInGameThread());
		const auto* Host = Game.GetSubsystem<UModAPIHostSubsystem>();
		return Host ? Host->GetRegistry() : nullptr;
	}

	UModExtensionSubsystem* FindExtensions(UWorld& World) const override
	{
		check(IsInGameThread());
		return World.GetSubsystem<UModExtensionSubsystem>();
	}
};

IMPLEMENT_MODULE(FModAPIModule, ModAPI)
