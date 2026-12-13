// Copyright (c) 2026 Nelaric Contributors
/** @file ModResourceGraph.h
 * @brief Specializes resource dependencies for a single native package.
 */
#pragma once

#include "ModContentBuilder.h"

/// Worker-side planning and specialization of portable resource slots.
namespace ModContent
{
/** @brief Hashes all resource inputs and builder revisions in slot order.
 * @param Package Validated, unmodified portable package.
 * @param Profile Immutable snapshot of the target game.
 * @param SurfaceBytes Accumulated render target bytes for the Mod.
 * Start at zero and retain the updated count across all packages.
 * @param Error Receives the first planning error.
 * @pre DecodeContent validated the package and all graph references.
 * @return A lowercase SHA-256 key, or an empty string on failure.
 * @note Combine this with package IR and host protocol identities for
 * the package cache. No resources are built or read from the cache.
 */
MODCONTENTBUILDER_API FString ComputePackageResourceKey(const FPortablePackage& Package,
                                                        const FModPlatformProfile& Profile, uint64& SurfaceBytes,
                                                        FString& Error);

/** @brief Builds resources and combines their external payloads.
 * @param Package Validated package owned exclusively by this worker.
 * @param Profile Immutable snapshot used for the package cache key.
 * @param Bulk Receives the package's external payload on success.
 * @param IsCancelled Reports deadline expiration or caller cancellation.
 * @param Error Receives the first planning, build or relocation error.
 * @pre DecodeContent validated the package and all graph references.
 * @post Success consumes the resource slots, rebases script boundaries
 * and leaves only package-local name and object fixups.
 * @return False leaves Package and Bulk unchanged. Resources may be
 * reused from authenticated local cache on a later attempt.
 */
MODCONTENTBUILDER_API bool MaterializePackage(FPortablePackage& Package, const FModPlatformProfile& Profile,
                                              TArray<uint8>& Bulk, TFunctionRef<bool()> IsCancelled, FString& Error);
} // namespace ModContent
