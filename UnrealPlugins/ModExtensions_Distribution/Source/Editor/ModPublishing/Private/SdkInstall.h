// Copyright (c) 2026 Nelaric Contributors
/** @file SdkInstall.h
 * @brief Local commit boundaries for an immutable catalog version and a
 * project SDK installation.
 */
#pragma once

#include "SdkCatalog.h"

namespace Mod::Publishing::Sdk
{
/** @brief Commits one explicitly selected bundle to an unused catalog
 * directory.
 * @pre The bundle and its dependencies have been validated. Destination is
 * the absolute release path.
 * @failure Returns false with Error without replacing an existing published
 * version.
 * @param Bundle SDK manifest and associated files.
 * @param Destination Local output reserved for this operation.
 * @param Error Diagnostic populated when the operation fails.
 * @return True if the release is available in the catalog.
 */
bool PublishBundle(const FBundle& Bundle, const FString& Destination, FString& Error);

/** @brief Stages every resolved bundle before touching project plugins, then
 * commits the lock last.
 * @pre Root is the absolute project directory. Bundles have unique names
 * and match Report.Release.
 * @validation Verifies ownership of existing plugin paths and checks each
 * filesystem operation.
 * @failure Records the error and rolls back in reverse order. Backups
 * remain available under Saved.
 * @param Bundles SDK and resolved development dependencies.
 * @param LockPath Path of the project's SDK selection.
 * @param Report Result with operation details and diagnostics.
 * @param Root Project or bundle root directory.
 * @return True if all selected SDKs were installed.
 */
bool Install(const FString& Root, const FString& LockPath, const TArray<FBundle>& Bundles, FModSdkReport& Report);
} // namespace Mod::Publishing::Sdk
