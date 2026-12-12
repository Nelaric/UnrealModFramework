// Copyright (c) 2026 Nelaric Contributors
/** @file ModAPIModule.h
 * @brief Provides access to the API services of a running game.
 */
#pragma once

#include "Modules/ModuleManager.h"

class UGameInstance;
class UModExtensionSubsystem;
class UWorld;

namespace Mod::API
{
class FRegistry;
} // namespace Mod::API

/** @brief Resolves game and world services on the game thread.
 * @details The owning subsystem controls each returned object's lifetime.
 * Resolve services again after a game instance or world changes.
 */
class IModAPIModule : public IModuleInterface
{
public:
	/** @brief Loads the API and its host modules if needed.
	 * @return The process-wide API module.
	 */
	static IModAPIModule& Get()
	{
		return FModuleManager::LoadModuleChecked<IModAPIModule>(TEXT("ModAPI"));
	}

	/** @brief Finds the registry managed by a game instance.
	 * @param Game Game instance owning the API host.
	 * @return The active registry or nullptr outside its lifetime.
	 */
	virtual Mod::API::FRegistry* FindRegistry(UGameInstance& Game) const = 0;

	/** @brief Finds the extension services for a world.
	 * @param World World owning the extension subsystem.
	 * @return The subsystem or nullptr for a world without one.
	 */
	virtual UModExtensionSubsystem* FindExtensions(UWorld& World) const = 0;
};
