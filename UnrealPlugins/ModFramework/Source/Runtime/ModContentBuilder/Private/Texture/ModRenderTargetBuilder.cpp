// Copyright (c) 2026 Nelaric Contributors
/** @file ModRenderTargetBuilder.cpp
 * @brief Checks the actual RHI before UE can allocate a render target.
 */
#include "ModRenderTargetBuilder.h"

#include "DynamicRHI.h"
#include "Engine/TextureRenderTarget2D.h"
#include "HAL/PlatformMemory.h"
#include "Niagara/ModVectorFieldFormat.h"
#include "PixelFormat.h"
#include "RHI.h"
#include "Texture/ModRenderTargetFormat.h"
#include "UObject/UnrealType.h"
#include "VectorField/VectorFieldStatic.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
THIRD_PARTY_INCLUDES_START
#include <d3d11.h>
#include <d3d12.h>
THIRD_PARTY_INCLUDES_END
#include "Windows/HideWindowsPlatformTypes.h"
#endif

namespace ModContent
{
#if PLATFORM_WINDOWS
namespace RenderTargets
{
// DXGI reports render-target support on the typed view. UE 5.6
// queries the typeless resource for these two color formats instead.
bool HasColorView(const FPixelFormatInfo& Info)
{
	if (!GDynamicRHI)
	{
		return false;
	}
	DXGI_FORMAT Color;
	if (Info.UnrealFormat == PF_B8G8R8A8 && Info.PlatformFormat == DXGI_FORMAT_B8G8R8A8_TYPELESS)
	{
		Color = DXGI_FORMAT_B8G8R8A8_UNORM;
	}
	else if (Info.UnrealFormat == PF_R8G8B8A8 && Info.PlatformFormat == DXGI_FORMAT_R8G8B8A8_TYPELESS)
	{
		Color = DXGI_FORMAT_R8G8B8A8_UNORM;
	}
	else
	{
		return false;
	}
	if (GDynamicRHI->GetInterfaceType() == ERHIInterfaceType::D3D12)
	{
		auto* Device = static_cast<ID3D12Device*>(GDynamicRHI->RHIGetNativeDevice());
		D3D12_FEATURE_DATA_FORMAT_SUPPORT View{};
		View.Format = Color;
		return Device && Device->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &View, sizeof(View)) >= 0 &&
		       (View.Support1 & D3D12_FORMAT_SUPPORT1_RENDER_TARGET) != 0;
	}
	if (GDynamicRHI->GetInterfaceType() == ERHIInterfaceType::D3D11)
	{
		auto* Device = static_cast<ID3D11Device*>(GDynamicRHI->RHIGetNativeDevice());
		uint32 Flags = 0;
		return Device && Device->CheckFormatSupport(Color, &Flags) >= 0 &&
		       (Flags & D3D11_FORMAT_SUPPORT_RENDER_TARGET) != 0;
	}
	return false;
}
} // namespace RenderTargets
#endif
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

void CaptureRenderTargetLimits(FModPlatformProfile& Profile)
{
	check(IsInGameThread());
	auto Limits = MakeShared<FRenderTargetLimits, ESPMode::ThreadSafe>();
	Limits->PlaneWidth = FMath::Min(Profile.MaxTextureDimension, GTextureRenderTarget2DMaxSizeX);
	Limits->PlaneHeight = FMath::Min(Profile.MaxTextureDimension, GTextureRenderTarget2DMaxSizeY);
	// The cube resource also creates one drawable two-dimensional face.
	Limits->CubeEdge = FMath::Min(Profile.MaxTextureDimension, int32(GetMaxCubeTextureDimension()));
	Limits->VolumeEdge = GSupportsVolumeTextureRendering ? int32(GMaxVolumeTextureDimensions) : 0;
	Limits->SampledVolumeEdge = GSupportsTexture3D ? int32(GMaxVolumeTextureDimensions) : 0;
	Limits->ArrayLayers = int32(GetMaxTextureArrayLayers());
	Limits->MipCount = GMaxTextureMipCount;
	Limits->ByteLimit = FMath::Min<uint64>(MaxSectionSize, FPlatformMemory::GetStats().AvailablePhysical / 4);

	const FByteProperty* Group = FindFProperty<FByteProperty>(UTexture::StaticClass(), TEXT("LODGroup"));
	if (const UEnum* Values = Group ? Group->GetIntPropertyEnum() : nullptr)
	{
		for (int32 Index = 0; Index < TEXTUREGROUP_MAX; ++Index)
		{
			Limits->Groups.Add(Values->GetNameStringByValue(Index));
		}
	}
	for (const FPixelFormatInfo& Info : GPixelFormats)
	{
		if (Info.Supported && Info.UnrealFormat != PF_Unknown && Info.BlockSizeX == 1 && Info.BlockSizeY == 1 &&
		    Info.BlockSizeZ == 1 && Info.BlockBytes > 0)
		{
			Limits->Flags[Info.UnrealFormat] = Info.Capabilities;
#if PLATFORM_WINDOWS
			if (!EnumHasAnyFlags(Info.Capabilities, EPixelFormatCapabilities::RenderTarget) &&
			    RenderTargets::HasColorView(Info))
			{
				Limits->Flags[Info.UnrealFormat] |= EPixelFormatCapabilities::RenderTarget;
			}
#endif
			Limits->Strides[Info.UnrealFormat] = uint32(Info.BlockBytes);
		}
	}
	Profile.RenderTargets = MoveTemp(Limits);
}

namespace RenderTargets
{
bool Fits(const Texture::FRenderTarget& Target, const FRenderTargetLimits& Limits, int32 MaxEdge)
{
	if (Target.Levels > Limits.MipCount ||
	    !Limits.Groups.ContainsByPredicate([&](const FString& Group)
	                                       { return Target.Group.Equals(Group, ESearchCase::IgnoreCase); }))
	{
		return false;
	}
	switch (Target.Shape)
	{
	case Texture::EShape::Plane:
		return Target.Width <= Limits.PlaneWidth && Target.Height <= Limits.PlaneHeight;
	case Texture::EShape::Cube:
		return Target.Width <= Limits.CubeEdge;
	case Texture::EShape::Array:
		return Target.Width <= MaxEdge && Target.Height <= MaxEdge && Target.Slices <= Limits.ArrayLayers;
	case Texture::EShape::Volume:
		return FMath::Max3(Target.Width, Target.Height, Target.Slices) <= Limits.VolumeEdge;
	default:
		return false;
	}
}

bool Supports(const Texture::FRenderTarget& Target, const FRenderTargetLimits& Limits)
{
	using EFlags = EPixelFormatCapabilities;
	EFlags Required = EFlags::TextureSample | EFlags::RenderTarget;
	Required |= Target.Shape == Texture::EShape::Volume ? EFlags::Texture3D : EFlags::Texture2D;
	if (Target.Shape == Texture::EShape::Cube)
	{
		Required |= EFlags::TextureCube;
	}
	if (Target.bUAV)
	{
		Required |= EFlags::UAV;
	}
	if (Target.Levels > 1)
	{
		Required |= EFlags::TextureMipmaps;
	}
	return EnumHasAllFlags(Limits.Flags[Target.Format], Required);
}
} // namespace RenderTargets

bool CheckSurfaceBudget(const FPortablePackage& Package, const FModPlatformProfile& Profile, uint64& Used,
                        FString& Error)
{
	uint64 Remaining = MaxSectionSize;
	const uint64 Limit = Profile.RenderTargets ? Profile.RenderTargets->ByteLimit : 0;
	uint64 DeviceBytes = Limit - FMath::Min(Used, Limit);
	// Vector fields are sample-only volumes. Mobile devices may support
	// these even when rendering directly into a volume is unavailable.
	for (const FResourceSlot& Slot : Package.Resources)
	{
		if (Slot.Kind != VectorField::Kind)
		{
			continue;
		}
		VectorField::FGrid Grid;
		TConstArrayView<uint8> Samples;
		const FRenderTargetLimits* Caps = Profile.RenderTargets.Get();
		using EFlags = EPixelFormatCapabilities;
		if (!VectorField::Read(Slot, Grid, Samples) || !Caps || Grid.Size.GetMax() > Caps->SampledVolumeEdge ||
		    Caps->Strides[PF_FloatRGBA] != VectorField::CellBytes ||
		    !EnumHasAllFlags(Caps->Flags[PF_FloatRGBA], EFlags::Texture3D | EFlags::TextureSample))
		{
			Error = TEXT("Static vector field volume is unsupported on ") + Profile.RHI;
			return false;
		}
		const uint64 Cells = Samples.Num() / VectorField::CellBytes;
		const uint64 Bytes =
		    Samples.Num() + (Grid.CPUAccess ? Cells * 3 * sizeof(UVectorFieldStatic::InternalFloatType) : 0);
		if (Bytes > DeviceBytes)
		{
			Error = TEXT("Vector field volumes exceed the device allocation budget.");
			return false;
		}
		DeviceBytes -= Bytes;
	}

	const bool bValid = Texture::ValidateRenderTargets(
	    Package, Remaining,
	    [&](const Texture::FRenderTarget& Target, FString& Failure)
	    {
		    if (!Profile.RenderTargets ||
		        !RenderTargets::Fits(Target, *Profile.RenderTargets, Profile.MaxTextureDimension))
		    {
			    Failure = TEXT("Render target dimensions or sampler group are unavailable on the current device.");
			    return false;
		    }
		    const FRenderTargetLimits& Limits = *Profile.RenderTargets;
		    if (!RenderTargets::Supports(Target, Limits) ||
		        (Target.bShared && Profile.RHI != TEXT("D3D11") && Profile.RHI != TEXT("D3D12")))
		    {
			    Failure = FString::Printf(TEXT("Render target format %s or its requested usage is unavailable on %s."),
			                              GetPixelFormatString(Target.Format), *Profile.RHI);
			    return false;
		    }
		    const uint32 Stride = Limits.Strides[Target.Format];
		    if (!Stride || Target.Texels > DeviceBytes / Stride)
		    {
			    Failure = TEXT("Render target surfaces exceed the device allocation budget.");
			    return false;
		    }
		    DeviceBytes -= Target.Texels * Stride;
		    return true;
	    },
	    Error);
	if (bValid)
	{
		Used = Limit - DeviceBytes;
	}
	return bValid;
}
} // namespace ModContent
