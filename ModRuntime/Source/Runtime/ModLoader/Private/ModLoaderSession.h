// Copyright (c) 2026 Nelaric Contributors
/** @file ModLoaderSession.h
 * @brief Identifies the gameplay process or Play In Editor session used for Mod loading.
 * @details Part of the ModLoader module.
 */
#pragma once

#include "ModLoader.h"

namespace Mod::Loader::Private
{
/** @brief Reports whether the process uses the game startup path.
 * @pre The caller has excluded commandlets.
 * @return True for cooked games and editor builds running as a game or server.
 */
bool IsGameProcess();

#if WITH_EDITOR
/** @brief Reports whether the current value is PIE active.
 * @return True when the PIE active condition holds.
 */
bool IsPIEActive();
/** @brief Reports whether the current value is current PIE completion.
 * @return True when the current PIE completion condition holds.
 */
bool IsCurrentPIECompletion();
/** @brief Returns the PIE startup results associated with Mod loading and
 * mounting.
 * @return The PIE startup results selected for Mod loading and mounting.
 */
TArray<FLoadResult> GetPIEStartupResults();
#endif
} // namespace Mod::Loader::Private
