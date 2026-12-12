// Copyright (c) 2026 Nelaric Contributors
/** @file PublishArchive.h
 * @brief Host-independent extraction of listing metadata from
 * author-selected .mod files.
 */
#pragma once

#include "ModProvider.h"

namespace Mod::Publishing
{
/** @brief Reads only the archive header, manifest and payload index. No payload is
 * mounted or executed.
 * @validation Checks bounded metadata ranges, declared identity and release
 * targets.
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
