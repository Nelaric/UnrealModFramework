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
inline FString SurfaceVariantName(uint8 SamplerMask)
{
	if (SamplerMask & TreeSampler)
	{
		const int32 Slots = int32(SamplerMask & 7);
		return (SamplerMask & AtlasSampler) ? FString::Printf(TEXT("M_UMF_TreeAtlas%d"), Slots)
		                                    : FString::Printf(TEXT("M_UMF_Tree%d"), Slots);
	}
	if (SamplerMask == TransformedSampler)
	{
		return TEXT("M_UMF_UV0");
	}
	return SamplerMask & AtlasSampler ? FString::Printf(TEXT("M_UMF_Atlas%d"), int32(SamplerMask & ~AtlasSampler))
	                                  : FString::Printf(TEXT("M_UMF_VT%d"), int32(SamplerMask));
}

/** @brief Resolves the cooked shader owner for a device.
 * @param Recipe Installed plugin material used as the generator.
 * @param SamplerMask Validated selection of sampler types.
 * @return Object path of the original or generated material.
 */
inline FString SurfaceOwnerPath(const FTextureSurface& Recipe, uint8 SamplerMask)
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
inline uint8 FindSurfaceOwner(const FString& Path, uint8& SamplerMask)
{
	SamplerMask = 0;
	if (!FPackageName::IsUnderGeneratedPackageSubPath(Path))
	{
		return TextureSurfaceId(Path);
	}
	const TCHAR Last = Path[Path.Len() - 1];
	if (Last < '0' || Last > '7')
	{
		return 0;
	}
	uint8 Mask = uint8(Last - '0');
	const auto Matches = [&](uint8 Candidate)
	{ return Path.EndsWith(FString(TEXT(".")) + SurfaceVariantName(Candidate), ESearchCase::IgnoreCase); };
	if (Matches(Mask | TreeSampler | AtlasSampler))
	{
		Mask |= TreeSampler | AtlasSampler;
	}
	else if (Matches(Mask | TreeSampler))
	{
		Mask |= TreeSampler;
	}
	else if (Matches(TransformedSampler))
	{
		Mask = TransformedSampler;
	}
	else if (Matches(Mask | AtlasSampler))
	{
		Mask |= AtlasSampler;
	}
	if (!Mask)
	{
		return 0;
	}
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
