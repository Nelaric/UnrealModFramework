// Copyright (c) 2026 Nelaric Contributors
/** @file ModArchiveReader.h
 * @brief Shared archive boundary for installation and execution.
 */
#pragma once

#include "ModPackageArchive.h"
#include "ModPackageFormat.h"

namespace Mod::Loader::Private
{
/** @brief Parse, hash and check one game-compatible archive.
 * @pre Policy and OutPackage are both null for inspection or both valid for admission.
 * @return False with a diagnostic on invalid input. Inspection never materializes a package.
 */
bool ReadArchive(FPreparationBudget Budget, FLoadResult& Result, TUniquePtr<IFileHandle> SuppliedArchive,
                 const FLoadPolicy* Policy, FPreparedPackage* OutPackage, const TSet<FString>* MountedIds);

/// @return Whether the unique target matches the running game and its release backend.
bool MatchCookTarget(const FJsonObject& Target, const PackageWire::FModCookTarget& Host, const FJsonObject& Release,
                     FPreparedPackage& Package, FLoadResult& Result);
} // namespace Mod::Loader::Private
