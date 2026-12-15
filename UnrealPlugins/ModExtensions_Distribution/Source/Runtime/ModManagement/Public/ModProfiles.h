// Copyright (c) 2026 Nelaric Contributors
/** @file ModProfiles.h
 * @brief Connects ModManagement profiles to startup and distribution.
 * @details All queries use the same process-wide game-thread selection.
 */
#pragma once

#include "Containers/Map.h"
#include "ModInstallation.h"

namespace Mod::Loader
{
struct FLoadPolicy;
}

/// Coordinates installed versions with the shared ModLoader session.
namespace Mod::Management
{
/** @brief Selects compatible archives for startup in dependency order.
 * @pre Call on the game thread.
 * @param Installed Current discovery snapshot, including legacy packages.
 * @param OutPaths Replaced with selected paths, empty on plan failure.
 * @param Policy Host policy whose selection constrains the profile.
 * @validation Inspects archives and delegates ordering to ModLoader.
 * @post Narrows selection without relaxing host admission rules.
 */
MODMANAGEMENT_API void SelectPackages(const TArray<FModInstallation>& Installed, TArray<FString>& OutPaths,
                                      Mod::Loader::FLoadPolicy& Policy);

/** @brief Queries the active profile's resolved installation set.
 * @pre Call on the game thread.
 * @return Desired installations in load order, empty on plan failure.
 */
MODMANAGEMENT_API TArray<FModInstallation> GetSelectedInstallations();

/** @brief Reads the active profile's exact version locks.
 * @pre Call on the game thread.
 * @return GUIDs mapped to protected versions, even if unavailable.
 */
MODMANAGEMENT_API TMap<FGuid, FString> GetPinnedVersions();
} // namespace Mod::Management
