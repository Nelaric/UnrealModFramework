// Copyright (c) 2026 Nelaric Contributors
/** @file LoadedEditorModules.h
 * @brief Tracks the Editor modules available to development builds.
 * @details Part of the ModFrameworkEditor module.
 */
#pragma once

#include "Containers/UnrealString.h"

class FJsonObject;

namespace Mod::FrameworkEditor
{
/** @brief Checks loaded Editor images against the UBT-owned files.
 * @param Expected Module records from the planned SDK target.
 * @param Engine Engine root used to resolve module files.
 * @param bReloaded Whether this Editor session reloaded module images.
 * @param OutReason Receives evidence that the live Editor is unsuitable.
 * @return True when the loaded modules are suitable for SDK extraction.
 */
bool CheckLoadedEditorModules(const FJsonObject& Expected, const FString& Engine, bool bReloaded, FString& OutReason);
} // namespace Mod::FrameworkEditor
