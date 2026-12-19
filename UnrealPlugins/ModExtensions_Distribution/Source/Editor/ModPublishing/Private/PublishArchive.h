// Copyright (c) 2026 Nelaric Contributors
/** @file PublishArchive.h
 * @brief Host-independent extraction of listing metadata from
 * author-selected .mod files.
 */
#pragma once

#include "ModProvider.h"

/// Archive metadata extraction for ModPublishing.
namespace Mod::Publishing
{
/** @brief Reads the archive header, manifest and payload index.
 * @validation Checks manifest digest, identity, wire version and exact
 * payload ranges. The loader verifies payload bytes on the player host.
 * @details Portable packages advertise all supported hosts together.
 * @post On success, Request contains the absolute upload source, operation,
 * listing and game version.
 * @failure Returns false with Error. Discard the partial request.
 * @param Error Diagnostic populated when the operation fails.
 * @param Path Filesystem path of the requested file or directory.
 * @param Request Parameters for the current operation.
 * @return True when the manifest and payload index are usable.
 */
bool ReadArchive(const FString& Path, FModProviderRequest& Request, FString& Error);
} // namespace Mod::Publishing
