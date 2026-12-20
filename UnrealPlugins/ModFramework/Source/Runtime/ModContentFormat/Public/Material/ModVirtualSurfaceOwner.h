// Copyright (c) 2026 Nelaric Contributors
/** @file ModVirtualSurfaceOwner.h
 * @brief Shares the cooker's generated material paths with the loader.
 */
#pragma once

#include "ModTextureSurfaces.h"
#include "Misc/PackageName.h"

/// Names are derived from the closed table of plugin surface recipes.
namespace ModContent::SurfaceIR
{
/** @brief Names one virtual variant inside its generator package.
 * @param VirtualRoles Nonzero set of virtual texture inputs.
 * @return A package leaf name, also used for the material export.
 */
inline FString VirtualSurfaceName(uint8 VirtualRoles)
{
	return FString::Printf(TEXT("M_UMF_VT%d"), int32(VirtualRoles));
}

/** @brief Resolves the cooked shader owner for a device.
 * @param Recipe Installed plugin material used as the generator.
 * @param VirtualRoles Validated selection of virtual samplers.
 * @return Object path of the original or generated material.
 */
inline FString SurfaceOwnerPath(const FTextureSurface& Recipe, uint8 VirtualRoles)
{
	if (!VirtualRoles)
	{
		return Recipe.Path;
	}
	const FString Package = FPackageName::ObjectPathToPackageName(FString(Recipe.Path));
	const FString Leaf = VirtualSurfaceName(VirtualRoles);
	const FString Generated = Package / FPackageName::GetGeneratedPackageSubPath() / Leaf;
	return Generated + TEXT(".") + Leaf;
}

/** @brief Identifies a cooked material from its exact installed path.
 * @param Path Object path observed in the host asset registry.
 * @param VirtualRoles Receives the sampler mask, zero for a base asset.
 * @return One-based recipe identifier, or zero for an unrelated asset.
 */
inline uint8 FindSurfaceOwner(const FString& Path, uint8& VirtualRoles)
{
	VirtualRoles = 0;
	if (!FPackageName::IsUnderGeneratedPackageSubPath(Path))
	{
		return TextureSurfaceId(Path);
	}
	const TCHAR Last = Path[Path.Len() - 1];
	if (Last < '1' || Last > '7')
	{
		return 0;
	}
	const uint8 Mask = uint8(Last - '0');
	const FString Leaf = VirtualSurfaceName(Mask);
	const FString Suffix =
	    FString(TEXT("/")) + FPackageName::GetGeneratedPackageSubPath() + TEXT("/") + Leaf + TEXT(".") + Leaf;
	if (!Path.EndsWith(Suffix, ESearchCase::IgnoreCase))
	{
		return 0;
	}
	const FString Parent = Path.LeftChop(Suffix.Len());
	const uint8 Id = TextureSurfaceId(Parent + TEXT(".") + FPackageName::GetShortName(Parent));
	const auto* Recipe = TextureSurface(Id);
	if (!Recipe || !Recipe->SupportsVirtualRoles(Mask))
	{
		return 0;
	}
	VirtualRoles = Mask;
	return Id;
}
} // namespace ModContent::SurfaceIR
