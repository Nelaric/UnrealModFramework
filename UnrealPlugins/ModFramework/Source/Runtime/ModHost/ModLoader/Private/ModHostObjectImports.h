// Copyright (c) 2026 Nelaric Contributors
/** @file ModHostObjectImports.h
 * @brief Resolves typed host assets before publishing portable Mods.
 */
#pragma once

#include "ModPackageArchive.h"

/// Host reference admission shared by preparation and mounting.
namespace Mod::Loader::Private
{
/** @brief Looks up installed exports absent from the disk asset index.
 * @param Package Admitted host dependencies and export proof results.
 * @param Budget Shared deadline and cancellation state.
 * @param Error Receives a lookup or preparation diagnostic.
 * @pre Run on the preparation worker before accessing the artifact cache.
 * @return False on cancellation, redirection or invalid input.
 */
bool PrepareHostObjectImports(FPreparedPackage& Package, FPreparationBudget Budget, FString& Error);

/** @brief Verifies installed hard references on the game thread.
 * @param Path Installed long package name validated by the mount service.
 * @param Imports Expected class of every imported object in the package.
 * @param Backend Native package backend selected by the host.
 * @param Result Receives the first missing or incompatible object.
 * @param Budget Shared deadline and cancellation state.
 * @return True when the package supplies every required object.
 * @validation Disk records, resident objects and header lookups may
 * prove the binding. No lookup loads or follows an asset redirect.
 */
bool ValidateHostObjectImports(const FString& Path, const FHostPackageImports& Imports, EBackend Backend,
                               FLoadResult& Result, FPreparationBudget Budget);
} // namespace Mod::Loader::Private
