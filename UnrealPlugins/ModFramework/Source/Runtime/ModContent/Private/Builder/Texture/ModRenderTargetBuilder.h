// Copyright (c) 2026 Nelaric Contributors
/** @file ModRenderTargetBuilder.h
 * @brief Checks target allocations before loading or linking a package.
 */
#pragma once

#include "ModContentBuilder.h"
#include "PixelFormat.h"

/// Platform restrictions on runtime texture allocations.
namespace ModContent
{
/// No RHI or UObject references cross the worker boundary.
struct FRenderTargetLimits
{
	int32 PlaneWidth = 0;
	int32 PlaneHeight = 0;
	int32 CubeEdge = 0;
	int32 VolumeEdge = 0;
	int32 SampledVolumeEdge = 0;
	int32 ArrayLayers = 0;
	int32 MipCount = 0;
	uint64 ByteLimit = 0;
	TArray<FString> Groups;
	EPixelFormatCapabilities Flags[PF_MAX]{};
	uint32 Strides[PF_MAX]{};
};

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
