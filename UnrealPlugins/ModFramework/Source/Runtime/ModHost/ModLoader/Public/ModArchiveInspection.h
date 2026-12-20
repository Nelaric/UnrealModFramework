// Copyright (c) 2026 Nelaric Contributors
/** @file ModArchiveInspection.h
 * @brief Read-only inspection of physical UMFMOD files before installation.
 */
#pragma once

#include "ModLoader.h"

class FJsonObject;

/** @brief Archive inspection shares the loader's package metadata and error
 * categories.
 */
namespace Mod::Loader
{
/** @brief Read the manifest for publication on any author host.
 * @param Archive Seekable, complete UMFMOD file.
 * @validation Checks both metadata sections, the manifest digest,
 * program declarations and exact payload ranges.
 * @return Null on invalid metadata. Payload bytes and installed game
 * compatibility are checked by InspectArchive on the player host.
 */
MODLOADER_API TSharedPtr<FJsonObject> ReadArchiveManifest(FArchive& Archive);

/** @brief Reads a complete archive from a physical file with any suffix,
 * including .partial.
 * @param Path Path to a file that remains stable for the duration of the
 * call.
 * @pre The host project's runtime configuration has been initialized.
 * Worker threads are supported.
 * @validation Checks the wire layout, manifest, target payload ranges,
 * program file layout, payload hashes and the host release. Portable
 * packages must match the compiled content contract.
 * @details Graph decoding and native generation take place during load.
 * @return Package identity and implementation metadata on success.
 * @failure Error and Detail describe why the file could not be read or used
 * on this host.
 * @sideeffects Performs synchronous reads only. Extraction, container
 * mounts, policy and execution remain the responsibility of the
 * normal load path.
 */
MODLOADER_API FLoadResult InspectArchive(const FString& Path);
} // namespace Mod::Loader
