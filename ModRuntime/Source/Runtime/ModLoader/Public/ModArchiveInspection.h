// Copyright (c) 2026 Nelaric Contributors
/** @file ModArchiveInspection.h
 * @brief Read-only inspection of physical UMFMOD files before installation.
 */
#pragma once

#include "ModLoader.h"

/** @brief Archive inspection shares the loader's package metadata and error
 * categories.
 */
namespace Mod::Loader
{
/** @brief Reads a complete archive from a physical file with any suffix,
 * including .partial.
 * @param Path Path to a file that remains stable for the duration of the
 * call.
 * @pre The host project's runtime configuration has been initialized.
 * Worker threads are supported.
 * @validation Checks the wire layout, manifest, target payload ranges,
 * native image headers and host release.
 * @return Metadata in Package on success. Use bDeclaresNative to query the
 * manifest.
 * @failure Error and Detail describe why the file could not be read or used
 * on this host.
 * @sideeffects Performs synchronous reads only. Extraction, container
 * mounts, policy and library loading remain the responsibility of the
 * normal load path.
 */
MODLOADER_API FLoadResult InspectArchive(const FString& Path);
} // namespace Mod::Loader
