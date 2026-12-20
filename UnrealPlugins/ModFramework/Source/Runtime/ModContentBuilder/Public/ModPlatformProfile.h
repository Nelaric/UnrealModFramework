// Copyright (c) 2026 Nelaric Contributors
/** @file ModPlatformProfile.h
 * @brief Captures ModContentBuilder inputs owned by the running engine.
 */
#pragma once

#include "ModContentBuilder.h"
#include "UObject/SoftObjectPath.h"

/// Host capabilities for platform-specific asset generation.
namespace ModContent
{
/** @brief Snapshots render, mesh and audio settings for worker threads.
 * @pre Call on the game thread after the host has loaded its settings.
 * @validation Checks RHI availability before reading device capabilities.
 * @return An owning snapshot. Device fields stay empty without an RHI.
 * @post The caller supplies the platform, architecture, contract digest
 * and container backend before dispatching any builders.
 */
MODCONTENTBUILDER_API FModPlatformProfile CapturePlatformProfile();

/// Host shader imports grouped by their registry-owned top-level asset.
struct FShaderRequests
{
	/// Exact material object paths and expected binding hashes.
	TMap<FString, FString> Materials;
	/// System object paths mapped to relative script paths and hashes.
	TMap<FString, TMap<FString, FString>> Systems;

	/** @brief Reports whether this graph can skip shader streaming.
	 * @return True when all export data is independent of host shaders.
	 */
	bool IsEmpty() const
	{
		return Materials.IsEmpty() && Systems.IsEmpty();
	}
};

/** @brief Collects the template names in one validated graph on a worker.
 * @param Content Decoded portable packages.
 * @param Profile Renderer capabilities captured on the game thread.
 * @param Remaining Maximum further template requests in the batch.
 * @param Requests Receives canonical names and their binding digests.
 * @param Error Receives the first malformed or conflicting request.
 * @return False when a template import exceeds its limits or conflicts.
 * @post Success decrements Remaining by the distinct template count.
 */
MODCONTENTBUILDER_API bool CollectShaderRequests(const FPortableContent& Content, const FModPlatformProfile& Profile,
                                                 int32& Remaining, FShaderRequests& Requests, FString& Error);

/** @brief Resolves approved requests through the host asset registry.
 * @param Requests Template names and the required binding digests.
 * @param Paths Receives paths from on-disk host registry records.
 * @param Error Receives a diagnostic when a template is unavailable.
 * @pre Called on the game thread before requesting any template loads.
 * @validation Checks the root, package, asset class and exact identity.
 * @return False if any request lacks an eligible host asset.
 */
MODCONTENTBUILDER_API bool ResolveShaderPaths(const FShaderRequests& Requests, TArray<FSoftObjectPath>& Paths,
                                              FString& Error);

/** @brief Snapshots shader programs from a completed host load.
 * @param Profile Captured render settings and destination catalog.
 * @param Requests Canonical names and required program binding digests.
 * @param Paths Host registry paths retained by the loader.
 * @param Error Receives the first missing or incompatible program.
 * @pre Called on the game thread while the worker is idle.
 * @validation Verifies the active RHI and the complete set of bindings.
 * @return True when every requested map was retained for worker use.
 */
MODCONTENTBUILDER_API bool CaptureShaderMaps(FModPlatformProfile& Profile, const FShaderRequests& Requests,
                                             TConstArrayView<FSoftObjectPath> Paths, FString& Error);

/** @brief Authenticates target shader streams before deriving cache keys.
 * @param Profile Snapshot containing the loaded template identities.
 * @param IsCancelled Reports cancellation or an expired deadline.
 * @param Error Diagnostic on missing or incompatible host resources.
 * @pre Called by the preparation worker after game-thread map capture.
 * @validation Uses only bytes from the captured package and export.
 * @return True for a complete catalog or a graph with no shader slots.
 * @failure The profile retains its preceding snapshot on failure.
 */
MODCONTENTBUILDER_API bool PrepareShaderStreams(FModPlatformProfile& Profile, TFunctionRef<bool()> IsCancelled,
                                                FString& Error);
} // namespace ModContent
