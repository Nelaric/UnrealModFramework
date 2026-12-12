// Copyright (c) 2026 Nelaric Contributors
/** @file ModRenderTargetFormat.cpp
 * @brief Validates UE 5.6 color targets using only the portable graph.
 */
#include "Texture/ModRenderTargetFormat.h"

#include "Properties/ModPropertyValidator.h"
#include "UObject/ObjectMacros.h"
#include "UObject/RenderingObjectVersion.h"

namespace ModContent::Texture
{
bool RenderTargetShape(FStringView Name, EShape& Shape)
{
	if (Name.Equals(TEXT("TextureRenderTarget2D"), ESearchCase::IgnoreCase))
	{
		Shape = EShape::Plane;
	}
	else if (Name.Equals(TEXT("TextureRenderTargetCube"), ESearchCase::IgnoreCase))
	{
		Shape = EShape::Cube;
	}
	else if (Name.Equals(TEXT("TextureRenderTarget2DArray"), ESearchCase::IgnoreCase))
	{
		Shape = EShape::Array;
	}
	else if (Name.Equals(TEXT("TextureRenderTargetVolume"), ESearchCase::IgnoreCase))
	{
		Shape = EShape::Volume;
	}
	else
	{
		return false;
	}
	return true;
}

namespace RenderTargets
{
// These are serializable color surfaces in the installed engine. A
// depth-stencil buffer cannot use the color-target creation path.
struct FColorFormat
{
	const TCHAR* Name;
	EPixelFormat Format;
	uint32 MaxBytes;
};

constexpr FColorFormat Colors[] = {
    {TEXT("PF_G8"), PF_G8, 1},
    {TEXT("PF_G16"), PF_G16, 2},
    {TEXT("PF_R8G8"), PF_R8G8, 2},
    {TEXT("PF_B8G8R8A8"), PF_B8G8R8A8, 4},
    {TEXT("PF_R8G8B8A8"), PF_R8G8B8A8, 4},
    {TEXT("PF_A16B16G16R16"), PF_A16B16G16R16, 8},
    {TEXT("PF_R16F"), PF_R16F, 2},
    {TEXT("PF_G16R16F"), PF_G16R16F, 4},
    {TEXT("PF_FloatRGBA"), PF_FloatRGBA, 8},
    {TEXT("PF_FloatRGB"), PF_FloatRGB, 8},
    {TEXT("PF_R32_FLOAT"), PF_R32_FLOAT, 4},
    {TEXT("PF_G32R32F"), PF_G32R32F, 8},
    {TEXT("PF_A32B32G32R32F"), PF_A32B32G32R32F, 16},
    {TEXT("PF_FloatR11G11B10"), PF_FloatR11G11B10, 4},
    {TEXT("PF_A2B10G10R10"), PF_A2B10G10R10, 4},
};

EPixelFormat PlaneFormat(FStringView Name)
{
	struct FMapping
	{
		const TCHAR* Name;
		EPixelFormat Format;
	};
	constexpr FMapping Formats[] = {
	    {TEXT("RTF_R8"), PF_G8},
	    {TEXT("RTF_RG8"), PF_R8G8},
	    {TEXT("RTF_RGBA8"), PF_B8G8R8A8},
	    {TEXT("RTF_RGBA8_SRGB"), PF_B8G8R8A8},
	    {TEXT("RTF_R16f"), PF_R16F},
	    {TEXT("RTF_RG16f"), PF_G16R16F},
	    {TEXT("RTF_RGBA16f"), PF_FloatRGBA},
	    {TEXT("RTF_R32f"), PF_R32_FLOAT},
	    {TEXT("RTF_RG32f"), PF_G32R32F},
	    {TEXT("RTF_RGBA32f"), PF_A32B32G32R32F},
	    {TEXT("RTF_RGB10A2"), PF_A2B10G10R10},
	};
	for (const FMapping& Entry : Formats)
	{
		if (Name.Equals(Entry.Name, ESearchCase::IgnoreCase))
		{
			return Entry.Format;
		}
	}
	return PF_Unknown;
}

FStringView EnumName(const FPortablePackage& Package, const FPropertySpan& Span, FStringView Scope)
{
	if (Span.Type != TEXT("ByteProperty") || Span.Size != 8 || Span.Relocations.Num() != 1 ||
	    Span.Relocations[0].Kind != ERelocation::Name || Span.Relocations[0].Number)
	{
		return {};
	}
	const FStringView Name(Package.Names[Span.Relocations[0].Index]);
	return Name.StartsWith(Scope, ESearchCase::IgnoreCase) ? Name.RightChop(Scope.Len()) : Name;
}

bool ReadField(const FPortablePackage& Package, const FPortableExport& Object, const FPropertySpan& Span,
               FRenderTarget& Target, EPixelFormat& Override, bool& bGenerateMips)
{
	const auto Is = [&Span](FStringView Name) { return Span.Name.Equals(Name, ESearchCase::IgnoreCase); };
	const bool bPlane = Target.Shape == EShape::Plane;
	const bool bCube = Target.Shape == EShape::Cube;
	const uint8* Value = Object.Data.GetData() + Span.Offset;
	if (Is(TEXT("SizeX")) || Is(TEXT("SizeY")) || Is(TEXT("SizeZ")) || Is(TEXT("Slices")))
	{
		if (Span.Type != TEXT("IntProperty") || Span.Size != 4 || !Span.Relocations.IsEmpty())
		{
			return false;
		}
		const int32 Extent = FPlatformMemory::ReadUnaligned<int32>(Value);
		if (Is(TEXT("SizeX")))
		{
			Target.Width = Extent;
		}
		else if (Is(TEXT("SizeY")) && !bCube)
		{
			Target.Height = Extent;
		}
		else if ((Is(TEXT("SizeZ")) && Target.Shape == EShape::Volume) ||
		         (Is(TEXT("Slices")) && Target.Shape == EShape::Array))
		{
			Target.Slices = Extent;
		}
		else
		{
			return false;
		}
	}
	else if (Is(TEXT("OverrideFormat")))
	{
		const FStringView Name = EnumName(Package, Span, TEXT("EPixelFormat::"));
		for (const FColorFormat& Entry : Colors)
		{
			if (Name.Equals(Entry.Name, ESearchCase::IgnoreCase))
			{
				Override = Entry.Format;
				return true;
			}
		}
		return Name.Equals(TEXT("PF_Unknown"), ESearchCase::IgnoreCase);
	}
	else if (Is(TEXT("RenderTargetFormat")))
	{
		Target.Format = PlaneFormat(EnumName(Package, Span, TEXT("ETextureRenderTargetFormat::")));
		return bPlane && Target.Format != PF_Unknown;
	}
	else if (Is(TEXT("bHDR")))
	{
		if (!bPlane)
		{
			Target.Format = Span.bBoolValue ? PF_FloatRGBA : PF_B8G8R8A8;
		}
		return Span.Type == TEXT("BoolProperty");
	}
	else if (Is(TEXT("bAutoGenerateMips")))
	{
		bGenerateMips = Span.bBoolValue;
		return (bPlane || bCube) && Span.Type == TEXT("BoolProperty");
	}
	else if (Is(TEXT("bSupportsUAV")))
	{
		Target.bUAV = Span.bBoolValue;
		return Span.Type == TEXT("BoolProperty");
	}
	else if (Is(TEXT("bGPUSharedFlag")))
	{
		Target.bShared = Span.bBoolValue;
		return bPlane && Span.Type == TEXT("BoolProperty");
	}
	else if (Is(TEXT("bForceLinearGamma")) || Is(TEXT("SRGB")))
	{
		return Span.Type == TEXT("BoolProperty");
	}
	else if (Is(TEXT("VirtualTextureStreaming")))
	{
		return Span.Type == TEXT("BoolProperty") && !Span.bBoolValue;
	}
	else if (Is(TEXT("TargetGamma")))
	{
		return Span.Type == TEXT("FloatProperty") && Span.Size == 4 && Span.Relocations.IsEmpty() &&
		       FMath::IsFinite(FPlatformMemory::ReadUnaligned<float>(Value));
	}
	else if (Is(TEXT("ClearColor")))
	{
		if (Span.Type != TEXT("StructProperty") || Span.Size != 16 || !Span.Relocations.IsEmpty())
		{
			return false;
		}
		for (int32 Index = 0; Index < 4; ++Index)
		{
			if (!FMath::IsFinite(FPlatformMemory::ReadUnaligned<float>(Value + Index * 4)))
			{
				return false;
			}
		}
	}
	else if (Is(TEXT("AddressX")) || Is(TEXT("AddressY")) || Is(TEXT("MipsAddressU")) || Is(TEXT("MipsAddressV")))
	{
		const FStringView Name = EnumName(Package, Span, TEXT("TextureAddress::"));
		return bPlane && (Name == TEXT("TA_Wrap") || Name == TEXT("TA_Clamp") || Name == TEXT("TA_Mirror"));
	}
	else if (Is(TEXT("Filter")) || Is(TEXT("MipsSamplerFilter")))
	{
		const FStringView Name = EnumName(Package, Span, TEXT("TextureFilter::"));
		return (bPlane || bCube || Is(TEXT("Filter"))) && (Name == TEXT("TF_Nearest") || Name == TEXT("TF_Bilinear") ||
		                                                   Name == TEXT("TF_Trilinear") || Name == TEXT("TF_Default"));
	}
	else if (Is(TEXT("LODGroup")))
	{
		Target.Group = EnumName(Package, Span, TEXT("TextureGroup::"));
		return Target.Group.StartsWith(TEXT("TEXTUREGROUP_")) && Target.Group != TEXT("TEXTUREGROUP_MAX");
	}
	return true;
}

bool Decode(const FPortablePackage& Package, const FPortableExport& Object, const FPortableImport& Type,
            TConstArrayView<FPropertySpan> Fields, FRenderTarget& Target, uint64& RemainingBytes)
{
	// Delta properties inherit from the native default object only.
	// Accepting another template would make omitted dimensions ambiguous.
	if (Object.Template >= 0 || (Object.ObjectFlags & RF_ClassDefaultObject) || Object.Super || Object.ScriptStart)
	{
		return false;
	}
	const FPortableImport& Defaults = Package.Imports[-Object.Template - 1];
	if (Defaults.Outer != Type.Outer || Defaults.ClassPackage != TEXT("/Script/Engine") ||
	    Defaults.ClassName != Type.ObjectName || Defaults.ObjectName != TEXT("Default__") + Type.ObjectName)
	{
		return false;
	}
	if (Target.Shape == EShape::Plane)
	{
		if (!Package.CustomVersions.ContainsByPredicate(
		        [](const FPortableVersion& Entry)
		        {
			        return Entry.Key == FRenderingObjectVersion::GUID &&
			               Entry.Version >= FRenderingObjectVersion::ExplicitSRGBSetting;
		        }))
		{
			return false;
		}
		Target.Width = Target.Height = 1;
	}
	else if (Target.Shape == EShape::Array || Target.Shape == EShape::Volume)
	{
		Target.Slices = 0;
	}

	EPixelFormat Override = PF_Unknown;
	bool bGenerateMips = false;
	for (const FPropertySpan& Span : Fields)
	{
		if (Span.bSkipped)
		{
			continue;
		}
		if (Span.Number || Span.ArrayIndex || !ReadField(Package, Object, Span, Target, Override, bGenerateMips))
		{
			return false;
		}
	}
	if (Override != PF_Unknown)
	{
		Target.Format = Override;
	}
	if (Target.Shape == EShape::Cube)
	{
		Target.Height = Target.Width;
		Target.Slices = 6;
	}
	if (Target.Width <= 0 || Target.Width > MaxEdge || Target.Height <= 0 || Target.Height > MaxEdge ||
	    Target.Slices <= 0 || Target.Slices > MaxSlices)
	{
		return false;
	}
	if (bGenerateMips)
	{
		Target.Levels = 1 + int32(FMath::FloorLog2(uint32(FMath::Max(Target.Width, Target.Height))));
	}
	// Cube targets own both the six-face texture and a 2D draw surface.
	const uint64 Planes = Target.Slices + (Target.Shape == EShape::Cube ? 1 : 0);
	for (int32 Level = 0; Level < Target.Levels; ++Level)
	{
		Target.Texels += Planes * FMath::Max(1, Target.Width >> Level) * FMath::Max(1, Target.Height >> Level);
	}
	for (const FColorFormat& Entry : Colors)
	{
		if (Entry.Format == Target.Format && Target.Texels <= RemainingBytes / Entry.MaxBytes)
		{
			RemainingBytes -= Target.Texels * Entry.MaxBytes;
			return true;
		}
	}
	return false;
}
} // namespace RenderTargets

bool ValidateRenderTargets(const FPortablePackage& Package, uint64& RemainingBytes,
                           TFunctionRef<bool(const FRenderTarget&, FString&)> Accept, FString& Error)
{
	uint64 Budget = RemainingBytes;
	TArray<FPropertySpan> Fields;
	for (const FPortableExport& Object : Package.Exports)
	{
		if (Object.Class >= 0)
		{
			continue;
		}
		const FPortableImport& Type = Package.Imports[-Object.Class - 1];
		FRenderTarget Target;
		if (!RenderTargetShape(Type.ObjectName, Target.Shape) ||
		    Package.Imports[-Type.Outer - 1].ObjectName != TEXT("/Script/Engine"))
		{
			continue;
		}
		if (!InspectProperties(Package, Object, Fields, Error) ||
		    !RenderTargets::Decode(Package, Object, Type, Fields, Target, Budget) || !Accept(Target, Error))
		{
			if (Error.IsEmpty())
			{
				Error = TEXT("Invalid or oversized render target description.");
			}
			Error = Package.PackageName + TEXT(".") + Object.ObjectName + TEXT(": ") + Error;
			return false;
		}
	}
	RemainingBytes = Budget;
	return true;
}
} // namespace ModContent::Texture
