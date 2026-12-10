// Copyright (c) 2026 Nelaric Contributors
/** @file ModLoaderPIE.h
 * @brief Manages Mod loading during Play In Editor sessions.
 * @details Part of the ModLoader module.
 */
#pragma once

#include "ModLoader.h"

#if WITH_EDITOR
namespace Mod::Loader::Private
{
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
} // namespace Mod::Loader::Private
#endif
