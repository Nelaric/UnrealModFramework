// Copyright (c) 2026 Nelaric Contributors
/** @file ModPackageMount.h
 * @brief Manages package mounts and their owned runtime resources.
 * @details Part of the ModLoader module.
 */
#pragma once

#include "IO/IoChunkId.h"
#include "ModPackageArchive.h"

namespace Mod::Loader::Private
{
/// Provides mounted container support for Mod loading and mounting.
struct FMountedContainer
{
	/// Filesystem location for pak used by the mounted container.
	FString PakPath;
	/// Records the header chunk selected for the mounted container.
	FIoChunkId HeaderChunk = FIoChunkId::InvalidChunkId;
};

/// Engine registrations retained to unmount a prepared Mod.
struct FMountedResources
{
	/// Filesystem location for content used by the mounted resources.
	FString ContentDirectory;
	/// Records the shader library selected for the mounted resources.
	FString ShaderLibrary;
	/// Collection of containers tracked by the mounted resources.
	TArray<FMountedContainer> Containers;
};

#if WITH_EDITOR && PLATFORM_WINDOWS
/// Initializes the PIE pak platform for Mod loading and mounting.
void InitializePIEPakPlatform();
#endif
/** @brief Validates and mounts prepared content on the Game Thread.
 * @param Result Mount root on entry; package names or an error on return.
 * @param Resources Receives the mounts and shader library to release later.
 * @details Failure attempts to roll back the mounts. RestartRequired means
 * the process may still contain registrations from this attempt.
 * @param Package Package supplied for the current operation.
 * @param bPIE Whether to apply the b PIE behavior.
 * @return True on success, or false when the operation cannot complete.
 */
bool MountPrepared(const FPreparedPackage& Package, bool bPIE, FLoadResult& Result, FMountedResources& Resources);
/** @brief Drains loading and collects packages before unmount.
 * @pre Call on the Game Thread with live Mod dispatch already stopped.
 * @return True when the named packages are gone and rendering is flushed.
 * On failure, Reason identifies the remaining package or active World.
 * @param PackageNames Package names supplied for the current operation.
 * @param Reason Reason supplied for the current operation.
 */
bool ReleaseModPackages(TConstArrayView<FName> PackageNames, FString& Reason);
/** @brief Removes recorded registrations after package references drain.
 * @pre ReleaseModPackages succeeded for this mount's packages.
 * @details A failed container removal may leave a partial mount. Retain
 * the mount record and apply the caller's restart policy.
 * @param Package Package supplied for the current operation.
 * @param Resources Resources supplied for the current operation.
 * @return True on success, or false when the operation cannot complete.
 */
bool UnmountPackage(const FMountedPackage& Package, const FMountedResources& Resources);
} // namespace Mod::Loader::Private
