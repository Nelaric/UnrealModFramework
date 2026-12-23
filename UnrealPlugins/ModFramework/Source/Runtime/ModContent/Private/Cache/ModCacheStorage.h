// Copyright (c) 2026 Nelaric Contributors
/** @file ModCacheStorage.h
 * @brief Physical storage for cache records and immutable native artifacts.
 */
#pragma once

#include "CoreMinimal.h"
#include "GenericPlatform/GenericPlatformFile.h"

/// Cache names use fixed components, SHA-256 digests and generation IDs.
namespace ModContent::CacheStorage
{
/** @brief Opens or creates an application-owned cache directory.
 * @param Layer Cache type directory name.
 * @param bCreate Whether to create missing directories.
 * @pre Layer is a constant directory component internal to this module.
 * @return Absolute native path or an empty string if missing or unsafe.
 */
FString Directory(const TCHAR* Layer, bool bCreate);

/** @brief Opens a regular file through the platform's physical layer.
 * @param Path Absolute path to a cache file.
 * @pre Path is derived from a verified cache directory.
 * @return A read handle, or null on a miss or a link.
 */
TUniquePtr<IFileHandle> OpenFile(const FString& Path);

/** @brief Creates an output in a fresh staging directory.
 * @param Path Absolute path to a new output file.
 * @pre Path consists of the staging root and one fixed component.
 * @return A write handle or null if occupied or unavailable.
 */
TUniquePtr<IFileHandle> CreateFileHandle(const FString& Path);

/** @brief Commits a complete authenticated record in a single rename.
 * @param Path File to publish under a verified cache directory.
 * @param Header Complete metadata and authentication tag.
 * @param Payload Optional bytes whose hash is in Header.
 * @return False on any write, sync or publish failure.
 */
bool PublishRecord(const FString& Path, TConstArrayView<uint8> Header, TConstArrayView<uint8> Payload = {});

/** @brief Reserves a new empty directory under Staging for one build.
 * @param Generation A newly generated lowercase GUID.
 * @return The owned path on success, or an empty string.
 */
FString CreateStage(const FString& Generation);

/** @brief Removes files owned by an uncommitted generation.
 * @param Stage Private staging or output directory owned by this build.
 * @param Names Fixed leaf names of outputs and their manifest.
 * @pre The generation has never been published through a signed locator.
 */
void DiscardGeneration(const FString& Stage, TConstArrayView<FString> Names);

/** @brief Moves a build into a previously unused generation directory.
 * @param Stage Staging directory with all files closed and flushed.
 * @param Destination Fresh artifact directory in the same cache.
 * @pre Both paths use the same internal generation ID.
 * @return True for an atomic directory move.
 */
bool PublishStage(const FString& Stage, const FString& Destination);

/** @brief Verifies exact file membership before native mounting.
 * @param Root Generation directory in the artifact cache.
 * @param Names Complete set of permitted names.
 * @return True if every entry is an expected regular file and all exist.
 */
bool CheckInventory(const FString& Root, TConstArrayView<FString> Names);
} // namespace ModContent::CacheStorage
