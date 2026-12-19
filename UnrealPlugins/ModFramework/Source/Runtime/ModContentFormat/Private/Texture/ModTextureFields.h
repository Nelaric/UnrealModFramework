// Copyright (c) 2026 Nelaric Contributors
/** @file ModTextureFields.h
 * @brief Decodes common texture tags without creating a UE texture.
 */
#pragma once

#include "Properties/ModPropertyValidator.h"

/// Shared sampler and color fields of dynamically allocated textures.
namespace ModContent::Texture::Fields
{
/** @brief Reads an enum name from a serialized byte property.
 * @param Package Package with validated name and relocation indices.
 * @param Span Tagged field borrowed from the package.
 * @param Scope Optional namespace prefix including both colons.
 * @return Unqualified name or an empty view on an invalid encoding.
 */
inline FStringView EnumName(const FPortablePackage& Package, const FPropertySpan& Span, FStringView Scope)
{
	if (Span.Type != TEXT("ByteProperty") || Span.Size != 8 || Span.Relocations.Num() != 1 ||
	    Span.Relocations[0].Kind != ERelocation::Name || Span.Relocations[0].Number)
	{
		return {};
	}
	const FStringView Name(Package.Names[Span.Relocations[0].Index]);
	return Name.StartsWith(Scope, ESearchCase::IgnoreCase) ? Name.RightChop(Scope.Len()) : Name;
}

/** @brief Checks the four literal components of a clear color.
 * @param Object Export containing the field.
 * @param Span Validated field extent in the export.
 * @return True for four finite floats without fixups.
 */
inline bool LinearColor(const FPortableExport& Object, const FPropertySpan& Span)
{
	if (Span.Type != TEXT("StructProperty") || Span.Parameter != TEXT("LinearColor") || Span.Size != 16 ||
	    !Span.Relocations.IsEmpty())
	{
		return false;
	}
	const uint8* Value = Object.Data.GetData() + Span.Offset;
	for (int32 Index = 0; Index < 4; ++Index)
	{
		if (!FMath::IsFinite(FPlatformMemory::ReadUnaligned<float>(Value + Index * 4)))
		{
			return false;
		}
	}
	return true;
}

/** @brief Checks an address mode used to build a sampler.
 * @param Package Owner of the field's validated name table.
 * @param Span Tagged field containing the addressing mode.
 * @return True for a UE texture addressing mode.
 */
inline bool Address(const FPortablePackage& Package, const FPropertySpan& Span)
{
	const FStringView Name = EnumName(Package, Span, TEXT("TextureAddress::"));
	return Name == TEXT("TA_Wrap") || Name == TEXT("TA_Clamp") || Name == TEXT("TA_Mirror");
}

/** @brief Checks a texture filter used to build a sampler.
 * @param Package Owner of the field's validated name table.
 * @param Span Tagged field containing the filter mode.
 * @return True for a UE texture filter or the group default.
 */
inline bool Filter(const FPortablePackage& Package, const FPropertySpan& Span)
{
	const FStringView Name = EnumName(Package, Span, TEXT("TextureFilter::"));
	return Name == TEXT("TF_Nearest") || Name == TEXT("TF_Bilinear") || Name == TEXT("TF_Trilinear") ||
	       Name == TEXT("TF_Default");
}
} // namespace ModContent::Texture::Fields
