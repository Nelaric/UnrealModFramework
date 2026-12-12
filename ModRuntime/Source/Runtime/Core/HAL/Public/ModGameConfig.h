// Copyright (c) 2026 Nelaric Contributors
/** @file ModGameConfig.h
 * @brief Shared UE configuration for Mod runtime modules.
 */
#pragma once

#include "Containers/UnrealString.h"

/// Project settings shared by the loader, gameplay and distribution modules.
namespace Mod
{
/** @brief Resolves the GameMod hierarchy rooted at Config/DefaultGameMod.ini.
 * @pre Call on the game thread after GConfig is initialized.
 * @return The GConfig key, even when the project has no Mod settings.
 * @sideeffects The first query loads the hierarchy into UE's config cache.
 */
HAL_API const FString& GameModIni();

/** @brief Reads the package discovery switch in the ModLoader section.
 * @pre Call on the game thread once GConfig is available.
 * @return The GameMod value, then the Game value, defaulting to true.
 */
HAL_API bool ShouldLoadModsAtStartup();

/** @brief Reads the directory watching switch in the ModLoader section.
 * @pre Call on the game thread once GConfig is available.
 * @return The GameMod value, then the Game value, defaulting to true.
 */
HAL_API bool ShouldWatchForModChanges();

/** @brief Checks automatic GameInstance and World preparation.
 * @pre Call on the game thread.
 * @return False before config initialization. Otherwise the GameMod
 * value takes precedence over Game and the default is true.
 */
HAL_API bool ShouldPrepareModWorldAtStartup();
} // namespace Mod
