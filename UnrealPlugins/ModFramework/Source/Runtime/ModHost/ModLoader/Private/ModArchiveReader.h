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
 * @param Budget Host limits on archive processing and materialization.
 * @param Result Receives metadata or a diagnostic for the rejected archive.
 * @param SuppliedArchive Open input handle whose ownership passes to the
 * reader.
 * @param OutPackage Receives staging paths or owned portable data.
 * Pass null for read-only inspection of a file with any suffix.
 * @param MountedIds Optional package identities already mounted by the
 * host.
 * @return False with a diagnostic on invalid input. Inspection never
 * materializes a package.
 */
bool ReadArchive(FPreparationBudget Budget, FLoadResult& Result, TUniquePtr<IFileHandle> SuppliedArchive,
                 FPreparedPackage* OutPackage, const TSet<FString>* MountedIds);

/** @brief Compare an asset package with this game's cook and release.
 * @param Target Single cook declaration from the package.
 * @param Host Running platform, architecture and cook flavor.
 * @param Release Game release metadata declaring the expected backend.
 * @param Package Receives the backend selected for the matched target.
 * @param Result Receives a diagnostic when the cook is incompatible.
 * @return Whether the unique target matches the running game and its
 * release backend.
 */
bool MatchCookTarget(const FJsonObject& Target, const PackageWire::FModCookTarget& Host, const FJsonObject& Release,
                     FPreparedPackage& Package, FLoadResult& Result);

/** @brief Match a portable Mod to the compiled host contract.
 * @param ContractDigest Canonical digest checked by ReadPrograms.
 * @param Host Target selected for the current process.
 * @param Release Validated release and optional published contract.
 * @param Package Receives the installed backend on success.
 * @param Result Receives a diagnostic on incompatibility.
 * @return Whether the host supports this contract and target.
 */
bool MatchPortableContract(const FString& ContractDigest, const PackageWire::FModCookTarget& Host,
                           const FJsonObject& Release, FPreparedPackage& Package, FLoadResult& Result);
} // namespace Mod::Loader::Private
