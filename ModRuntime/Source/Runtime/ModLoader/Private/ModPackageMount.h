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
/** @brief Configures cooked content support for an editor build.
 * @pre Called during module startup in an uncooked editor build outside commandlets.
 * @validation Checks the cooked-content opt-in and -NoPak, then resolves the host backend with ReadHostBackend.
 * @sideeffects Initializes the Pak platform if needed or adds IoStore options to game subprocesses from the editor.
 * @failure Leaves the existing backend in use when the host release cannot be resolved.
 */
void ConfigureEditorContentBackend();
#endif
/** @brief Validates and mounts prepared content on the Game Thread.
 * @pre The caller has confirmed the game process or active PIE session can mount Mods.
 * @param Package Prepared archive and its container paths.
 * @param Result Supplies the package root and receives package names or an error.
 * @param Resources Receives the mounts and shader library to release later.
 * @validation Checks the engine backend and verifies content belongs to the declared Mod package root.
 * @details Failure attempts to roll back the mounts. RestartRequired means
 * the process may still contain registrations from this attempt.
 * @return True on success, or false when the operation cannot complete.
 */
bool MountPrepared(const FPreparedPackage& Package, FLoadResult& Result, FMountedResources& Resources);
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
