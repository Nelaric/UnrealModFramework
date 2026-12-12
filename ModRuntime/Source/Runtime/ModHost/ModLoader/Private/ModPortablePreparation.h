// Copyright (c) 2026 Nelaric Contributors
/** @file ModPortablePreparation.h
 * @brief Separates admitted target materialization from native game-thread
 * mounting.
 */
#pragma once

#include "ModPackageArchive.h"

namespace ModContent
{
struct FModPlatformProfile;
}

/// Startup and watch workers share these content preparation boundaries.
namespace Mod::Loader::Private
{
/** @brief Stages a complete verified set of target-native containers for one
 * admitted Mod.
 * @param Package Verified source bytes and destination for the resolved
 * artifact.
 * @param Result Admission identity and error information.
 * @param Budget Cancellation and absolute deadline shared with the caller.
 * @param Host Game thread snapshot of the running target.
 * @pre The archive and its release identity have been admitted.
 * @return False with a diagnostic and no mount on failure.
 */
bool PreparePortableContent(FPreparedPackage& Package, FLoadResult& Result, FPreparationBudget Budget,
                            const ModContent::FModPlatformProfile& Host);
} // namespace Mod::Loader::Private
