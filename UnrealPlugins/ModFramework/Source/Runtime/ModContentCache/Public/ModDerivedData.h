// Copyright (c) 2026 Nelaric Contributors
/** @file ModDerivedData.h
 * @brief Persistent, local derived data for the portable Mod materializer.
 * @details The calling host owns archive admission, even on cache hits.
 */
#pragma once

#include "CoreMinimal.h"

/// Local caches with synchronous, worker-safe operations.
namespace ModContent
{
/// Byte caches have independent namespaces and authentication domains.
enum class ECacheLayer : uint8
{
	/// One platform resource, shareable across packages with the same inputs.
	Resource,
	/// One linked native package with a complete set of resource dependencies.
	Package
};

/// Provenance of one final container set.
struct FArtifactKey
{
	/// Lowercase SHA-256 of the exact admitted .mod archive.
	FString ArchiveSha256;
	/// Lowercase SHA-256 of the verified host compatibility contract.
	FString ContractDigest;
	/// Lowercase SHA-256 of target properties that affect the container format.
	FString TargetKey;
	/// Lowercase SHA-256 of ordered package keys and the dependency closure.
	FString PackageKey;
	/// Nonempty version covering the materializer, linker and container writers.
	FString BuilderVersion;
	/// Whether the host requires an indexed .utoc and .ucas beside its Pak.
	bool bIoStore = false;
	/// Optional cancellation or deadline check, excluded from identity.
	TFunction<bool()> IsCancelled = {};
};

/** @brief Hashes ordered, length-delimited UTF-8 fields using SHA-256.
 * @param Fields Domain, version and relevant inputs in canonical order.
 * @pre Supply boundaries between groups. Each field may contain up to
 * 1,048,576 characters.
 * @return Lowercase hex digest or an empty string on error.
 */
MODCONTENTCACHE_API FString CacheKey(TConstArrayView<FString> Fields);

/** @brief Reads a previously built resource or package after authentication.
 * @param Layer Selects the independent storage and validation domain.
 * @param Key Lowercase SHA-256 of the inputs, dependencies, version and
 * applicable target settings.
 * @param Out Receives bytes only after the exact record has been verified.
 * @return False on a miss, invalid key or corruption. Out is unchanged.
 */
MODCONTENTCACHE_API bool ReadDerivedData(ECacheLayer Layer, const FString& Key, TArray<uint8>& Out);

/** @brief Publishes one complete build output atomically.
 * @param Layer Distinguishes resource data from package data.
 * @param Key Lowercase SHA-256 of the canonical inputs.
 * @param Bytes Immutable output produced by the trusted builder.
 * @pre The key accounts for every input that can affect these bytes.
 * @return False for invalid keys, oversized records or write errors. The
 * caller can still use its output.
 */
MODCONTENTCACHE_API bool WriteDerivedData(ECacheLayer Layer, const FString& Key, TConstArrayView<uint8> Bytes);

/** @brief Finds or builds one authenticated native container generation.
 * @param Key Identity derived from the admitted archive and the actual host.
 * @param Build Writes to the supplied Pak stream and, for IoStore only,
 * non-null Toc and Data streams. Report errors via the final argument.
 * Never seek, close or retain a stream.
 * @param OutRoot Receives the immutable generation directory only on success.
 * @param Error Receives a diagnostic on failure.
 * @pre Admit the archive before calling. Build can reuse authenticated
 * records but must never copy unknown files into its outputs. Do not
 * recursively request the same artifact from Build.
 * @return True after all files have been validated and committed. Failed
 * builds cannot replace a mounted set.
 */
MODCONTENTCACHE_API bool PrepareArtifact(const FArtifactKey& Key,
                                         TFunctionRef<bool(FArchive&, FArchive*, FArchive*, FString&)> Build,
                                         FString& OutRoot, FString& Error);
} // namespace ModContent
