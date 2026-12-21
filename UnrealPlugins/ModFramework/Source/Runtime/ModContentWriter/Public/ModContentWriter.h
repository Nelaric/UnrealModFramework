// Copyright (c) 2026 Nelaric Contributors
/** @file ModContentWriter.h
 * @brief Generates native containers in the ModContentWriter module.
 * @details A preparation worker owns all input and output storage.
 */
#pragma once

#include "CoreMinimal.h"

/// Native packages and containers for the current game's content backend.
namespace ModContent
{
struct FPortableContent;
struct FModPlatformProfile;

/// Build identities of the native writers used by a single host backend.
struct FContentWriterIdentity
{
	/// Inputs to package linking and serialization.
	const TCHAR* Package;
	/// Inputs to registry and final container generation.
	const TCHAR* Container;
};

/** @brief Selects the compiled writer identities for local cache lookups.
 * @param bIoStore Whether to select the Zen and IoStore writers.
 * @return Source digests embedded at build time for the active backend.
 */
MODCONTENTWRITER_API FContentWriterIdentity GetContentWriterIdentity(bool bIoStore);

/** @brief Assembles the registry and all native packages into one Mod.
 * @param Content Admitted graph consumed by this operation.
 * @param Profile Immutable target snapshot for the current host.
 * @param ProjectName Admitted archive name used for the virtual mount.
 * @param PackageKeys Ordered package digests for the cache, one per graph
 * member. Include the host, profile, resource and writer identities.
 * @param Pak Empty output for the registry and any legacy files.
 * @param Toc Empty IoStore index output, null for legacy packages.
 * @param Data Empty IoStore data output, null for legacy packages.
 * @param IsCancelled Synchronous cancellation or deadline predicate.
 * @param Error Receives the first failure diagnostic.
 * @pre The caller admitted the source, symbols and serialization contracts,
 * computed keys before specialization and owns distinct output streams.
 * @validation Checks backend and input agreement, authenticated cached
 * records, native package layout, registry metadata and container limits.
 * @post The caller closes the output streams. No mount is performed.
 * @failure Discard the consumed graph and all partial outputs. Completed
 * resource and package entries remain eligible for reuse.
 * @return True only after every required file was written.
 */
MODCONTENTWRITER_API bool WriteContent(FPortableContent& Content, const FModPlatformProfile& Profile,
                                       const FString& ProjectName, TConstArrayView<FString> PackageKeys, FArchive& Pak,
                                       FArchive* Toc, FArchive* Data, TFunctionRef<bool()> IsCancelled, FString& Error);
} // namespace ModContent
