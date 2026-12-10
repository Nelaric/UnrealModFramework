// Copyright (c) 2026 Nelaric Contributors
#pragma once

#include "IO/IoChunkId.h"
#include "ModPackageArchive.h"

namespace Mod::Loader::Private
{
struct FMountedContainer
{
	FString PakPath;
	FIoChunkId HeaderChunk = FIoChunkId::InvalidChunkId;
};

/// Engine registrations retained to unmount a prepared Mod.
struct FMountedResources
{
	FString ContentDirectory;
	FString ShaderLibrary;
	TArray<FMountedContainer> Containers;
};

#if WITH_EDITOR && PLATFORM_WINDOWS
void InitializePIEPakPlatform();
#endif
/** @brief Validates and mounts prepared content on the Game Thread.
 * @param Result Mount root on entry; package names or an error on return.
 * @param Resources Receives the mounts and shader library to release later.
 * @details Failure attempts to roll back the mounts. RestartRequired means
 * the process may still contain registrations from this attempt.
 */
bool MountPrepared(const FPreparedPackage& Package, bool bPIE, FLoadResult& Result, FMountedResources& Resources);
/** @brief Drains loading and collects packages before unmount.
 * @pre Call on the Game Thread with live Mod dispatch already stopped.
 * @return True when the named packages are gone and rendering is flushed.
 * On failure, Reason identifies the remaining package or active World.
 */
bool ReleaseModPackages(TConstArrayView<FName> PackageNames, FString& Reason);
/** @brief Removes recorded registrations after package references drain.
 * @pre ReleaseModPackages succeeded for this mount's packages.
 * @details A failed container removal may leave a partial mount. Retain
 * the mount record and apply the caller's restart policy.
 */
bool UnmountPackage(const FMountedPackage& Package, const FMountedResources& Resources);
} // namespace Mod::Loader::Private
