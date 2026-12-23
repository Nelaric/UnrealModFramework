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
/** @brief Names one sampler variant inside its generator package.
 * @param SamplerMask Nonzero validated sampler mask.
 * @return A package leaf name, also used for the material export.
 */
inline FString SurfaceVariantName(uint16 SamplerMask)
{
	return FString::Printf(TEXT("M_UMF_Surface%d"), int32(SamplerMask));
}

/** @brief Resolves the cooked shader owner for a device.
 * @param Recipe Installed plugin material used as the generator.
 * @param SamplerMask Validated selection of sampler types.
 * @return Object path of the original or generated material.
 */
inline FString SurfaceOwnerPath(const FTextureSurface& Recipe, uint16 SamplerMask)
{
	if (!SamplerMask)
	{
		return Recipe.Path;
	}
	const FString Package = FPackageName::ObjectPathToPackageName(FString(Recipe.Path));
	const FString Leaf = SurfaceVariantName(SamplerMask);
	const FString Generated = Package / FPackageName::GetGeneratedPackageSubPath() / Leaf;
	return Generated + TEXT(".") + Leaf;
}

/** @brief Identifies a cooked material from its exact installed path.
 * @param Path Object path observed in the host asset registry.
 * @param SamplerMask Receives the sampler mask, zero for a base asset.
 * @return One-based recipe identifier, or zero for an unrelated asset.
 */
inline uint8 FindSurfaceOwner(const FString& Path, uint16& SamplerMask)
{
	SamplerMask = 0;
	if (!FPackageName::IsUnderGeneratedPackageSubPath(Path))
	{
		return TextureSurfaceId(Path);
	}
	// The decimal suffix includes all virtual roles and source flags.
	// Rebuild the entire suffix below to reject aliases and extra digits.
	int32 Value = 0;
	int32 Place = 1;
	for (int32 I = Path.Len() - 1; I >= 0 && Place <= LastSamplerMask; --I)
	{
		if (Path[I] < '0' || Path[I] > '9')
		{
			break;
		}
		Value += (Path[I] - '0') * Place;
		Place *= 10;
	}
	if (Value <= 0 || Value > LastSamplerMask)
	{
		return 0;
	}
	const uint16 Mask = uint16(Value);
	const FString Leaf = SurfaceVariantName(Mask);
	const FString Suffix =
	    FString(TEXT("/")) + FPackageName::GetGeneratedPackageSubPath() + TEXT("/") + Leaf + TEXT(".") + Leaf;
	if (!Path.EndsWith(Suffix, ESearchCase::IgnoreCase))
	{
		return 0;
	}
	const FString Parent = Path.LeftChop(Suffix.Len());
	const uint8 Id = TextureSurfaceId(Parent + TEXT(".") + FPackageName::GetShortName(Parent));
	const auto* Recipe = TextureSurface(Id);
	if (!Recipe || !Recipe->SupportsSamplerMask(Mask))
	{
		return 0;
	}
	SamplerMask = Mask;
	return Id;
}
} // namespace ModContent::SurfaceIR
