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
 * @return The cache key for GConfig queries, including when no settings exist.
 * @sideeffects The first query loads the hierarchy into UE's config cache.
 */
HAL_API const FString& GameModIni();
} // namespace Mod
