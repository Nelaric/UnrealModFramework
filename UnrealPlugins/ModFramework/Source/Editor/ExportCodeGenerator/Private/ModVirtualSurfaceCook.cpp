// Copyright (c) 2026 Nelaric Contributors
/** @file ModVirtualSurfaceCook.cpp
 * @brief Generates virtual sampler variants from the plugin's surface
 * materials during a portable game cook.
 */
#include "CookPackageSplitter.h"

#include "AssetRegistry/IAssetRegistry.h"
#include "Engine/Texture2D.h"
#include "Hash/Blake3.h"
#include "HostContentExporter.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Material/ModVirtualSurfaceOwner.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "Misc/CoreMisc.h"
#include "UObject/Package.h"

namespace Mod::ExportCodeGenerator
{
DEFINE_LOG_CATEGORY_STATIC(LogModVirtualSurfaceCook, Log, All);
namespace VirtualSurfaceCook
{
using namespace ModContent::SurfaceIR;

// Different source aspect ratios prevent the shader compiler from
// combining two roles into one VT stack. Independent Mod inputs can
// then have different tile sizes, borders, dimensions and UDIM grids.
struct FSample
{
	const TCHAR* Name;
	int32 Width;
	int32 Height;
	TextureCompressionSettings Compression;
	EMaterialSamplerType Sampler;
	FColor Default;
};

const FSample Samples[] = {
    {TEXT("LinearColor"), 128, 128, TC_Default, SAMPLERTYPE_VirtualColor, FColor::White},
    {TEXT("UMF_Normal"), 256, 128, TC_Normalmap, SAMPLERTYPE_VirtualNormal, FColor(128, 128, 255)},
    {TEXT("UMF_Masks"), 128, 256, TC_Masks, SAMPLERTYPE_VirtualMasks, FColor(255, 255, 0)}};

UTexture2D* CreateDefault(UMaterial& Material, const FSample& Sample)
{
	const FString Name = FString(TEXT("T_")) + Sample.Name;
	auto* Texture = NewObject<UTexture2D>(&Material, FName(*Name), RF_Public);
	TArray<FColor> Pixels;
	Pixels.Init(Sample.Default, Sample.Width * Sample.Height);
	Texture->PreEditChange(nullptr);
	Texture->CompressionSettings = Sample.Compression;
	Texture->SRGB = Sample.Sampler == SAMPLERTYPE_VirtualColor;
	Texture->VirtualTextureStreaming = true;
	Texture->AddressX = Texture->AddressY = TA_Wrap;
	Texture->MipGenSettings = TMGS_SimpleAverage;
	Texture->Source.Init(Sample.Width, Sample.Height, 1, 1, TSF_BGRA8,
	                     reinterpret_cast<const uint8*>(Pixels.GetData()));
	Texture->PostEditChange();
	Texture->SetLightingGuid(FGuid::NewDeterministicGuid(Texture->GetPathName()));
	return Texture;
}

FGuid SurfaceIdentity(const UMaterial& Base, uint8 VirtualRoles)
{
	// Invalidate both the generated package and the shader map when a
	// sample's compile-time parameters change, even with an unchanged base.
	FString Key = Base.GetPathName();
	for (int32 Role = 0; Role < UE_ARRAY_COUNT(Samples); ++Role)
	{
		if (VirtualRoles & (1u << Role))
		{
			const auto& Sample = Samples[Role];
			Key += FString::Printf(TEXT("|%s/%d/%d/%d/%d/%s"), Sample.Name, Sample.Width, Sample.Height,
			                       int32(Sample.Compression), int32(Sample.Sampler), *Sample.Default.ToHex());
		}
	}
	return FGuid::Combine(Base.StateId, FGuid::NewDeterministicGuid(Key, VirtualRoles));
}

bool PrepareSurface(UMaterial& Material, const UMaterial& Base, const FTextureSurface& Recipe, uint8 VirtualRoles)
{
	uint8 Bound = 0;
	for (UMaterialExpression* Expression : Material.GetExpressions())
	{
		auto* Node = Cast<UMaterialExpressionTextureSampleParameter2D>(Expression);
		if (!Node)
		{
			continue;
		}
		if (!Node->IsIn(&Material) || Node->SamplerSource != SSM_FromTextureAsset || Node->TextureObject.Expression)
		{
			return false;
		}
		const int32 Role = MakeArrayView(Samples).IndexOfByPredicate([Node](const FSample& Sample)
		                                                             { return Node->ParameterName == Sample.Name; });
		if (Role == INDEX_NONE || (Bound & (1u << Role)))
		{
			return false;
		}
		Bound |= 1u << Role;
		if (VirtualRoles & (1u << Role))
		{
			const auto& Sample = Samples[Role];
			Node->Texture = CreateDefault(Material, Sample);
			Node->SamplerType = Sample.Sampler;
			if (UMaterialExpressionTextureBase::GetSamplerTypeForTexture(Node->Texture) != Sample.Sampler)
			{
				return false;
			}
		}
	}
	if (Bound != Recipe.TextureRoles())
	{
		return false;
	}
	Material.StateId = SurfaceIdentity(Base, VirtualRoles);
	Material.UpdateCachedExpressionData();
	const auto& References = Material.GetReferencedTextures();
	int32 VirtualCount = 0;
	for (const auto& Reference : References)
	{
		const auto* Texture = Cast<UTexture2D>(Reference.Get());
		if (!Texture || (Texture->VirtualTextureStreaming && !Texture->IsIn(&Material)))
		{
			return false;
		}
		VirtualCount += Texture->VirtualTextureStreaming ? 1 : 0;
	}
	return References.Num() == FMath::CountBits(uint64(Bound)) &&
	       VirtualCount == FMath::CountBits(uint64(VirtualRoles));
}
} // namespace VirtualSurfaceCook

/** @brief Adds material assets to UE's generated packages only.
 * @details The owner is a normal plugin asset. Its serialized source
 * and all game materials remain untouched by this splitter.
 */
class FVirtualSurfaceSplitter final : public ICookPackageSplitter
{
public:
	static FString GetSplitterDebugName()
	{
		return TEXT("ModFrameworkVirtualSurface");
	}

	static bool ShouldSplit(UObject* Object)
	{
		using namespace ModContent::SurfaceIR;
		if (!Object->GetName().StartsWith(TEXT("M_UMF_")) || !Object->HasAnyFlags(RF_Public))
		{
			return false;
		}
		const auto* Recipe = TextureSurface(TextureSurfaceId(Object->GetPathName()));
		if (!Recipe || !Recipe->bHasTexture || !HostContent::IsEnabled())
		{
			return false;
		}
		// Match the texture cooker's host and target checks. PostEditChange
		// would otherwise remove VT from a generated default texture.
		for (const ITargetPlatform* Target : GetTargetPlatformManagerRef().GetActiveTargetPlatforms())
		{
			if (Target && !Target->HasEditorOnlyData() && !Target->IsServerOnly() &&
			    UTexture::IsVirtualTexturingEnabled(Target))
			{
				return true;
			}
		}
		return false;
	}

	virtual TArray<FGeneratedPackage> GetGenerateList(const UPackage*, const UObject* OwnerObject) override
	{
		using namespace ModContent::SurfaceIR;
		const auto& Material = *CastChecked<UMaterial>(OwnerObject);
		const auto* Recipe = TextureSurface(TextureSurfaceId(Material.GetPathName()));
		TArray<FGeneratedPackage> Packages;
		if (Recipe)
		{
			for (uint8 Mask = 1; Mask <= Recipe->TextureRoles(); ++Mask)
			{
				if (!Recipe->SupportsVirtualRoles(Mask))
				{
					continue;
				}
				auto& Entry = Packages.AddDefaulted_GetRef();
				Entry.RelativePath = VirtualSurfaceName(Mask);
				Entry.SetCreateAsMap(false);
				const auto Id = VirtualSurfaceCook::SurfaceIdentity(Material, Mask);
				Entry.GenerationHash = FBlake3::HashBuffer(&Id, sizeof(Id));
			}
		}
		return Packages;
	}

	virtual bool PopulateGeneratedPackage(FPopulateContext& Context) override
	{
		using namespace ModContent::SurfaceIR;
		auto* Base = Cast<UMaterial>(Context.GetOwnerObject());
		const auto* Target = Context.GetTargetGeneratedPackage();
		if (!Base || !Target || !Target->Package || Target->RelativePath.IsEmpty())
		{
			return false;
		}
		const FString& Leaf = Target->RelativePath;
		const uint8 Mask = uint8(Leaf[Leaf.Len() - 1] - '0');
		const auto* Recipe = TextureSurface(TextureSurfaceId(Base->GetPathName()));
		if (!Mask || !Recipe || !Recipe->SupportsVirtualRoles(Mask) || Leaf != VirtualSurfaceName(Mask) ||
		    Target->Package->GetName() + TEXT(".") + Leaf != SurfaceOwnerPath(*Recipe, Mask))
		{
			return false;
		}
		UMaterial* Material = DuplicateObject<UMaterial>(Base, Target->Package, FName(*Leaf));
		if (!Material || !Material->IsAsset() || Material->GetOuter() != Target->Package ||
		    !VirtualSurfaceCook::PrepareSurface(*Material, *Base, *Recipe, Mask))
		{
			UE_LOG(LogModVirtualSurfaceCook, Error, TEXT("Cannot prepare virtual sampler bindings for %s."),
			       *Target->Package->GetName());
			return false;
		}
		return true;
	}
};

REGISTER_COOKPACKAGE_SPLITTER(FVirtualSurfaceSplitter, UMaterial);
} // namespace Mod::ExportCodeGenerator
