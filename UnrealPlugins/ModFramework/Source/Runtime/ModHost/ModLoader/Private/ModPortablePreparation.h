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
struct FPortableContent;
} // namespace ModContent

/// Startup and watch workers share these content preparation boundaries.
namespace Mod::Loader::Private
{
/** @brief Decodes one admitted graph on the worker before specialization.
 * @param Package Admitted archive owning the portable sections.
 * @param Result Admission identity and error information.
 * @param Budget Cancellation and deadline shared with the caller.
 * @param Content Receives the validated graph.
 * @return False for an invalid archive or unsupported native target.
 * @post Success frees the original portable input sections.
 */
bool DecodePortableContent(FPreparedPackage& Package, FLoadResult& Result, FPreparationBudget Budget,
                           ModContent::FPortableContent& Content);

/** @brief Stages a complete verified set of target-native containers for one
 * admitted Mod.
 * @param Package Destination for the resolved artifact.
 * @param Content Graph validated by DecodePortableContent.
 * @param Result Admission identity and error information.
 * @param Budget Cancellation and absolute deadline shared with the caller.
 * @param Host Game thread snapshot of the running target.
 * @pre The archive and its release identity have been admitted.
 * @return False with a diagnostic and no mount on failure.
 */
bool PreparePortableContent(FPreparedPackage& Package, ModContent::FPortableContent& Content, FLoadResult& Result,
                            FPreparationBudget Budget, const ModContent::FModPlatformProfile& Host);
} // namespace Mod::Loader::Private
