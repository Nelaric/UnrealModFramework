// Copyright (c) 2026 Nelaric Contributors
/** @file ModRenderTargetFormat.h
 * @brief Describes texture allocations driven by UE render target tags.
 */
#pragma once

#include "ModPortableContent.h"
#include "PixelFormat.h"
#include "Texture/ModTextureFormat.h"

/// Information needed before UE creates a render target on load.
namespace ModContent::Texture
{
/// Checked dimensions and flags decoded from the asset's tagged fields.
struct FRenderTarget
{
	/// Surface layout selected by the exact native class.
	EShape Shape = EShape::Plane;
	/// Resolved color format, including any explicit pixel override.
	EPixelFormat Format = PF_FloatRGBA;
	/// Width of the highest resolution level.
	int32 Width = 0;
	/// Height of the highest resolution level.
	int32 Height = 0;
	/// Number of array layers, cube faces or depth planes.
	int32 Slices = 1;
	/// Number of allocated mip levels.
	int32 Levels = 1;
	/// Whether shaders require unordered write access.
	bool bUAV = false;
	/// Whether the target must support GPU resource sharing.
	bool bShared = false;
	/// Device profile group used for the sampler and filtering policy.
	FStringView Group = TEXT("TEXTUREGROUP_RenderTarget");
	/// Texel count across all mips, faces and auxiliary surfaces.
	uint64 Texels = 0;
};

/** @brief Matches the four fixed render target layouts in UE 5.6.
 * @param Name Native class name from the Engine script package.
 * @param Shape Receives the corresponding shape on success.
 * @return True only for a supported concrete render target.
 */
MODCONTENTFORMAT_API bool RenderTargetShape(FStringView Name, EShape& Shape);

/** @brief Checks native allocation descriptions without loading assets.
 * @param Package Portable package with validated symbols and offsets.
 * @param RemainingBytes Allocation budget shared across packages.
 * @param Accept Checks additional device restrictions for each target.
 * @param Error Receives the first invalid or incompatible target.
 * @pre The graph has valid import indices and relocation spans.
 * @validation Checks dimensions, format, mips, sampler and color data.
 * @return True when all targets fit the budget and device restrictions.
 * @post Success subtracts the total storage of this package's targets.
 */
MODCONTENTFORMAT_API bool ValidateRenderTargets(const FPortablePackage& Package, uint64& RemainingBytes,
                                                TFunctionRef<bool(const FRenderTarget&, FString&)> Accept,
                                                FString& Error);
} // namespace ModContent::Texture
