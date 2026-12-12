// Copyright (c) 2026 Nelaric Contributors
/** @file ModArchiveInspection.h
 * @brief Read-only ModLoader inspection of physical UMFMOD archives.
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
 * @validation Checks the layout, manifest, ranges, WASM framing, hashes
 * and host release. Portable content must match the compiled contract.
 * @details Content graph decoding and native generation follow admission.
 * @return Package identity and implementation metadata on success.
 * @failure Error and Detail describe why the file could not be read or used
 * on this host.
 * @sideeffects Performs synchronous reads only. Extraction, container
 * mounts, policy and execution remain the responsibility of the
 * normal load path.
 */
MODLOADER_API FLoadResult InspectArchive(const FString& Path);
} // namespace Mod::Loader
