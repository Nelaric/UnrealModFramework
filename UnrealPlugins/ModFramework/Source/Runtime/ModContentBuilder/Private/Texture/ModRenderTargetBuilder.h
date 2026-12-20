// Copyright (c) 2026 Nelaric Contributors
/** @file ModRenderTargetBuilder.h
 * @brief Checks target allocations before loading or linking a package.
 */
#pragma once

#include "ModContentBuilder.h"

/// Platform restrictions on runtime texture allocations.
namespace ModContent
{
/** @brief Snapshots surface limits for an initialized graphics device.
 * @param Profile Receives the immutable capabilities of the running RHI.
 * @pre Call on the game thread after selecting an active renderer.
 */
void CaptureRenderTargetLimits(FModPlatformProfile& Profile);

/** @brief Checks render targets and vector volumes against the device.
 * @param Package Portable package with validated imports and tags.
 * @param Profile Immutable capabilities from the game thread.
 * @param Used Bytes already reserved by other packages in this Mod.
 * @param Error Receives the first unsupported target or layout.
 * @return True if the package requires no incompatible surfaces.
 */
bool CheckSurfaceBudget(const FPortablePackage& Package, const FModPlatformProfile& Profile, uint64& Used,
                        FString& Error);
} // namespace ModContent
