// Copyright (c) 2026 Nelaric Contributors
/** @file ModArchiveReader.h
 * @brief ModLoader archive boundary for installation and execution.
 */
#pragma once

#include "ModPackageArchive.h"
#include "ModPackageFormat.h"

namespace Mod::Loader::Private
{
/** @brief Parses, hashes and checks a game-compatible archive.
 * @param Budget Cancellation and deadline for this operation.
 * @param Result Input path and destination for metadata or diagnostics.
 * @param SuppliedArchive Optional handle consumed within the call.
 * @param Policy Host authorization or null for inspection.
 * @param OutPackage Preparation state or null for inspection.
 * @param MountedIds Optional IDs to verify without staging.
 * @pre Policy and OutPackage are both null or both valid.
 * @return False on invalid input. Inspection never writes assets.
 */
bool ReadArchive(FPreparationBudget Budget, FLoadResult& Result, TUniquePtr<IFileHandle> SuppliedArchive,
                 const FLoadPolicy* Policy, FPreparedPackage* OutPackage, const TSet<FString>* MountedIds);

/** @brief Compares a legacy single-target cook to its host.
 * @param Target Legacy target descriptor.
 * @param Host Running game platform and architecture.
 * @param Release Validated host release.
 * @param Package Receives the matching backend on success.
 * @param Result Receives the failure reason.
 * @return Whether the target matches the game, engine and backend.
 */
bool MatchCookTarget(const FJsonObject& Target, const PackageWire::FModCookTarget& Host, const FJsonObject& Release,
                     FPreparedPackage& Package, FLoadResult& Result);

/** @brief Binds a portable declaration to the compiled host contract.
 * @param ContractDigest Canonical digest checked by ReadPrograms.
 * @param Release Validated host release.
 * @param Package Receives the installed backend on success.
 * @param Result Receives the failure reason.
 * @return False if the contract is absent, stale or incompatible.
 */
bool MatchPortableContract(const FString& ContractDigest, const FJsonObject& Release, FPreparedPackage& Package,
                           FLoadResult& Result);
} // namespace Mod::Loader::Private
