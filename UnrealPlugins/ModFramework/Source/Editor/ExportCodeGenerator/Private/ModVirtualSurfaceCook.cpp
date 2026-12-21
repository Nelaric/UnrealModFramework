// Copyright (c) 2026 Nelaric Contributors
/** @file ModVirtualSurfaceCook.cpp
 * @brief Cooks portable texture sampling and SpeedTree vertex offsets.
 */
#include "CookPackageSplitter.h"

#include "AssetRegistry/IAssetRegistry.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "Engine/Texture2D.h"
#include "Hash/Blake3.h"
#include "HostContentExporter.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Material/ModVirtualSurfaceOwner.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionAdd.h"
#include "Materials/MaterialExpressionAppendVector.h"
#include "Materials/MaterialExpressionConstant2Vector.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionDotProduct.h"
#include "Materials/MaterialExpressionFmod.h"
#include "Materials/MaterialExpressionIf.h"
#include "Materials/MaterialExpressionLinearInterpolate.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionPanner.h"
#include "Materials/MaterialExpressionPreviousFrameSwitch.h"
#include "Materials/MaterialExpressionSpeedTree.h"
#include "Materials/MaterialExpressionTime.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Misc/CoreMisc.h"
#include "RHIStrings.h"
#include "RenderUtils.h"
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
    {TEXT("UMF_Masks"), 128, 256, TC_Masks, SAMPLERTYPE_VirtualMasks, FColor(255, 255, 0)},
    {TEXT("UMF_Coverage"), 512, 128, TC_Masks, SAMPLERTYPE_VirtualMasks, FColor::White},
    {TEXT("UMF_Emission"), 128, 512, TC_Default, SAMPLERTYPE_VirtualColor, FColor::White}};

const FSample CoverageDefault{TEXT("UMF_Coverage"), 4, 4, TC_Masks, SAMPLERTYPE_Masks, FColor::White};
const FSample EmissionDefault{TEXT("UMF_Emission"), 4, 4, TC_Default, SAMPLERTYPE_Color, FColor::White};
const FSample AtlasDefault{TEXT("LinearColor"), 4, 4, TC_Default, SAMPLERTYPE_LinearColor, FColor::White};

UTexture2D* CreateDefault(UMaterial& Material, const FSample& Sample)
{
	const FString Name = FString(TEXT("T_")) + Sample.Name;
	auto* Texture = NewObject<UTexture2D>(&Material, FName(*Name), RF_Public);
	TArray<FColor> Pixels;
	Pixels.Init(Sample.Default, Sample.Width * Sample.Height);
	Texture->PreEditChange(nullptr);
	Texture->CompressionSettings = Sample.Compression;
	Texture->SRGB = Sample.Sampler == SAMPLERTYPE_VirtualColor || Sample.Sampler == SAMPLERTYPE_Color;
	const bool bAtlas = Sample.Sampler == SAMPLERTYPE_LinearColor;
	const bool bVirtual = Sample.Sampler == SAMPLERTYPE_VirtualColor || Sample.Sampler == SAMPLERTYPE_VirtualMasks ||
	                      Sample.Sampler == SAMPLERTYPE_VirtualNormal;
	Texture->VirtualTextureStreaming = bVirtual;
	Texture->AddressX = Texture->AddressY = bAtlas ? TA_Clamp : TA_Wrap;
	Texture->MipGenSettings = bVirtual ? TMGS_SimpleAverage : TMGS_NoMipmaps;
	Texture->Source.Init(Sample.Width, Sample.Height, 1, 1, TSF_BGRA8,
	                     reinterpret_cast<const uint8*>(Pixels.GetData()));
	Texture->PostEditChange();
	Texture->SetLightingGuid(FGuid::NewDeterministicGuid(Texture->GetPathName()));
	return Texture;
}

const FLinearColor AtlasUV(0.f, 0.5f, 0.f, 0.f);

// The native node bakes its threshold into HLSL. This fixed host code
// only tests visibility, using the current view in both frame passes
// just like UE. No Mod-supplied text enters the compiler.
constexpr TCHAR BillboardTest[] = TEXT("if (TreeGeometry != 4.0f || TreeThreshold >= 1.0f) return 0.0f;\n")
    TEXT("float3 TreeView = normalize(float3(ResolvedView.ViewForward.xy, 0.0f));\n")
        TEXT("float3 TreeNormal = normalize(float3(Parameters.TangentToWorld[2].xy, 0.0f));\n")
            TEXT("return dot(TreeView, TreeNormal) > -1.0f + TreeThreshold * 0.25f ? 1.0f : 0.0f;");

// Native GetMaterialMask reads both inputs as half before subtracting.
// Preserve this rounding on mobile, including exact equality at the clip.
constexpr TCHAR MaskDifference[] = TEXT("return (float)((half)RawMask) - (float)((half)MaskThreshold);");

// UE resolves desktop MSAA through eight coverage steps with strict
// upper bounds. The mobile base pass uses four alpha levels. Pick a
// representative inside each band before the mask is stored as half.
// At a cutoff of one, avoid 0/0 and give equality zero MSAA coverage.
constexpr TCHAR MaskCoverage[] = TEXT(R"(half RawValue = (half)RawMask;
half Cutoff = (half)MaskThreshold;
float Delta = (float)RawValue - (float)Cutoff;
if (ResolvedView.NumSceneColorMSAASamples <= 1 || Delta < 0.0f) return Delta;
#if defined(IS_MOBILE_BASE_PASS) && IS_MOBILE_BASE_PASS
if (Cutoff >= 1.0f) return Delta > 0.0f ? 1.0f : -0.25f;
half MobileDelta = RawValue - Cutoff;
float Ratio = MobileDelta / (1.0 - Cutoff);
return min(3.0f, floor((Ratio + 0.25f) * 4.0f) - 1.0f) * 0.25f;
#elif FORWARD_SHADING && SUPPORTS_PIXEL_COVERAGE
if (Cutoff >= 1.0f) return Delta > 0.0f ? 1.0f : 0.0f;
float Ratio = Delta / (1.0f - (float)Cutoff);
if (Ratio <= 0.010f) return 0.0f;
return (ceil(min(Ratio, 1.0f) * 8.0f) - 0.5f) * 0.125f;
#else
return Delta;
#endif)");

// UE builds both the generated package's asset registry edges and its
// incremental cook hash from the dependencies reported by the splitter.
// Retain only texture packages that survive the sampler substitutions.
struct FSurfaceInputs
{
	UTexture* Retained[TextureRoleCount]{};
	const FSample* Generated[TextureRoleCount]{};
	uint64 Controls = 0;
	bool bAtlas = false;
	FGuid StateId;

	bool Read(const UMaterial& Base, const FTextureSurface& Recipe, uint16 SamplerMask)
	{
		bAtlas = (SamplerMask & AtlasSampler) != 0;
		Controls = TransformMask(Recipe.ActiveRoles(SamplerMask), Recipe.UVChannelCount(), SamplerMask,
		                         Recipe.Blend == ESurfaceBlend::Masked) |
		           Recipe.LightingMask();
		FString Key = Base.GetPathName();
		if (Controls & LightingControls)
		{
			Key += TEXT("|TintSample=Select(Uniform,Original)|LitEmission=RGB*Select(1,Color)");
		}
		if (SamplerMask & EmissionSampler)
		{
			Key += TEXT("|Emission=SeparateColor");
		}
		if (Controls & (1ull << MaskClip))
		{
			Key += TEXT("|OpacityMaskClipValue=0|");
			Key += (SamplerMask & AlphaToCoverage) ? MaskCoverage : MaskDifference;
		}
		if (Controls & MaskControls)
		{
			Key += TEXT("|OpacityMask=Lerp(Dot(Color,Weights),Dot(Color,Target)+Offset,Alpha)*Gain+Bias");
		}
		if (Controls & (1ull << PackedMask))
		{
			Key += TEXT("|MaskSource=Select(Color,ORM,Emission)");
		}
		if (SamplerMask & TreeSampler)
		{
			Key += TEXT("|SpeedTree(Geometry,Wind,LOD,Previous,ExtraBendWS,Threshold0/1)|");
			Key += BillboardTest;
		}
		Key += TEXT("|Sum(Raw,UnMirror)*Scale+Offset|Pan(GameTime/RealTime,Frac,Loop,Gain,FullPrecision)");
		for (int32 Role = 0; Role < TextureRoleCount; ++Role)
		{
			if (!(Recipe.ActiveRoles(SamplerMask) & (1u << Role)))
			{
				continue;
			}
			const bool bUseAtlas = Role == 0 && bAtlas;
			const bool bVirtual = (SamplerMask & (1u << Role)) != 0;
			if (bUseAtlas || bVirtual || Role == CoverageRole || Role == EmissionRole)
			{
				const auto& Sample = bUseAtlas              ? AtlasDefault
				                     : bVirtual             ? Samples[Role]
				                     : Role == EmissionRole ? EmissionDefault
				                                            : CoverageDefault;
				Generated[Role] = &Sample;
				Key += FString::Printf(TEXT("|%s/%d/%d/%d/%d/%d/%s"), Sample.Name, Sample.Width, Sample.Height,
				                       int32(Sample.Compression), int32(Sample.Sampler),
				                       int32(bUseAtlas ? SSM_Clamp_WorldGroupSettings : SSM_FromTextureAsset),
				                       *Sample.Default.ToHex());
				continue;
			}

			UTexture*& Texture = Retained[Role];
			if (!Base.GetTextureParameterValue(FHashedMaterialParameterInfo(Samples[Role].Name), Texture) ||
			    !IsValid(Texture) || !Texture->IsAsset() || Texture->GetOutermost() == Base.GetOutermost() ||
			    Texture->VirtualTextureStreaming)
			{
				UE_LOG(LogModVirtualSurfaceCook, Error, TEXT("Cannot resolve texture %s retained by %s."),
				       Samples[Role].Name, *Base.GetPathName());
				return false;
			}
			Key += FString::Printf(TEXT("|%s=%s"), Samples[Role].Name, *Texture->GetPathName());
		}

		// A changed parameter default also changes the serialized material,
		// even when neither the base asset nor a parameter name changed.
		ForEachControl(
		    [&Key](const TCHAR* Name, const FLinearColor& Value) {
			    Key += FString::Printf(TEXT("|%s=%s"), Name,
			                           *BytesToHex(reinterpret_cast<const uint8*>(&Value), sizeof(Value)));
		    });
		StateId = FGuid::Combine(Base.StateId, FGuid::NewDeterministicGuid(Key, SamplerMask));
		return true;
	}

	template <typename T> void ForEachControl(T Visit) const
	{
		if (bAtlas)
		{
			Visit(AtlasCoordinates, AtlasUV);
		}
		for (int32 I = 0; I < TransformCount; ++I)
		{
			if (Controls & (1ull << I))
			{
				Visit(TransformParameters[I], DefaultTransform(I));
			}
		}
	}

	void AddDependencies(TArray<FAssetDependency>& Out) const
	{
		using EProperty = UE::AssetRegistry::EDependencyProperty;
		for (const UTexture* Texture : Retained)
		{
			if (Texture)
			{
				Out.AddUnique(FAssetDependency::PackageDependency(
				    Texture->GetOutermost()->GetFName(), EProperty::Hard | EProperty::Game | EProperty::Build));
			}
		}
	}
};

template <typename T> T* AddNode(UMaterial& Material, const FString& Name)
{
	auto* Node = NewObject<T>(&Material, FName(*Name));
	Node->Material = &Material;
	Node->MaterialExpressionGuid = FGuid::NewDeterministicGuid(Node->GetPathName());
	Material.GetExpressionCollection().AddExpression(Node);
	return Node;
}

UMaterialExpressionVectorParameter* CoordinateVector(UMaterial& Material, const TCHAR* Name, FLinearColor Default)
{
	auto* Parameter = AddNode<UMaterialExpressionVectorParameter>(Material, Name);
	Parameter->ParameterName = Name;
	Parameter->DefaultValue = Default;
	Parameter->ExpressionGUID = FGuid::NewDeterministicGuid(Parameter->GetPathName(), 1);
	return Parameter;
}

// All samplers can share the same vertex inputs. Pack each original
// pair alongside its native Un Mirror result so UE supplies both the
// tangent handedness and the matching texture coordinate derivatives.
struct FUVSources
{
	UMaterialExpression* Channels[MaxUVChannels]{};
	UMaterialExpressionTime* Game = nullptr;
	UMaterialExpressionTime* Real = nullptr;
	UMaterialExpressionConstant2Vector* Zero = nullptr;

	void Build(UMaterial& Material, int32 Count)
	{
		// Share UE's current and previous frame clocks across all samples.
		Game = AddNode<UMaterialExpressionTime>(Material, TEXT("UMF_GameTime"));
		Real = AddNode<UMaterialExpressionTime>(Material, TEXT("UMF_RealTime"));
		Real->bIgnorePause = true;
		Zero = AddNode<UMaterialExpressionConstant2Vector>(Material, TEXT("UMF_ZeroUV"));
		Zero->R = Zero->G = 0.f;
		for (int32 Channel = 0; Channel < Count; ++Channel)
		{
			const FString Name = FString::Printf(TEXT("UMF_SourceUV%d"), Channel);
			auto* Raw = AddNode<UMaterialExpressionTextureCoordinate>(Material, Name);
			auto* Fixed = AddNode<UMaterialExpressionTextureCoordinate>(Material, Name + TEXT("_UnMirror"));
			Raw->CoordinateIndex = Fixed->CoordinateIndex = Channel;
			Fixed->UnMirrorU = Fixed->UnMirrorV = true;
			auto* Pair = AddNode<UMaterialExpressionAppendVector>(Material, Name + TEXT("_Pair"));
			Pair->A.Connect(0, Raw);
			Pair->B.Connect(0, Fixed);
			Channels[Channel] = Pair;
		}
	}
};

// Sum all channel contributions before the single texture fetch.
// Keep XY and ZW separate until every raw and mirrored pair is weighted.
UMaterialExpression* BlendUV(UMaterial& Material, int32 Role, const FUVSources& Sources)
{
	UMaterialExpression* Total = nullptr;
	for (int32 Channel = 0; Channel < MaxUVChannels && Sources.Channels[Channel]; ++Channel)
	{
		const int32 Index = UVWeightIndex(Channel, Role);
		const FString Prefix(TransformParameters[Index]);
		auto* Weights = CoordinateVector(Material, TransformParameters[Index], DefaultTransform(Index));
		// A vector parameter's first pin supplies RGB. Append the
		// alpha pin explicitly for the unmirrored V coefficient.
		auto* RGBA = AddNode<UMaterialExpressionAppendVector>(Material, Prefix + TEXT("_RGBA"));
		RGBA->A.Connect(0, Weights);
		RGBA->B.Connect(4, Weights);
		auto* Term = AddNode<UMaterialExpressionMultiply>(Material, Prefix + TEXT("_Weighted"));
		Term->A.Connect(0, Sources.Channels[Channel]);
		Term->B.Connect(0, RGBA);
		if (Total)
		{
			auto* Sum = AddNode<UMaterialExpressionAdd>(Material, Prefix + TEXT("_Accumulated"));
			Sum->A.Connect(0, Total);
			Sum->B.Connect(0, Term);
			Total = Sum;
		}
		else
		{
			Total = Term;
		}
	}

	auto* UV = AddNode<UMaterialExpressionAdd>(Material, FString(TransformParameters[Role]) + TEXT("_Combined"));
	UV->A.Connect(0, Total);
	UV->A.SetMask(1, 1, 1, 0, 0);
	UV->B.Connect(0, Total);
	UV->B.SetMask(1, 0, 0, 1, 1);
	return UV;
}

UMaterialExpression* PanOffset(UMaterial& Material, int32 Role, int32 Slot, const FUVSources& Sources)
{
	const int32 MotionIndex = PanMotionIndex(Slot, Role);
	const int32 LoopIndex = PanSettingsIndex(Slot, Role);
	const FString Prefix(TransformParameters[MotionIndex]);
	auto* Motion = CoordinateVector(Material, TransformParameters[MotionIndex], DefaultTransform(MotionIndex));
	auto* Clock = AddNode<UMaterialExpressionIf>(Material, Prefix + TEXT("_Clock"));
	Clock->A.Connect(3, Motion);
	Clock->ConstB = 0.5f;
	Clock->ALessThanB.Connect(0, Sources.Game);
	Clock->AGreaterThanB.Connect(0, Sources.Real);

	// Time applies its period before the speed multiplication. Keep a
	// nonzero divisor even when a shader evaluates the unused branch.
	auto* Settings = CoordinateVector(Material, TransformParameters[LoopIndex], DefaultTransform(LoopIndex));
	auto* Wrapped = AddNode<UMaterialExpressionFmod>(Material, Prefix + TEXT("_Remainder"));
	Wrapped->A.Connect(0, Clock);
	Wrapped->B.Connect(3, Settings);
	auto* Phase = AddNode<UMaterialExpressionIf>(Material, Prefix + TEXT("_Loop"));
	Phase->A.Connect(4, Settings);
	Phase->ConstB = 0.5f;
	Phase->ALessThanB.Connect(0, Clock);
	Phase->AGreaterThanB.Connect(0, Wrapped);

	// Isolate the displacement so scaling a fractional pan cannot move
	// the wrap point or apply the scale twice to the base coordinates.
	auto Pan = [&](const TCHAR* Suffix, bool bFractional)
	{
		auto* Node = AddNode<UMaterialExpressionPanner>(Material, Prefix + Suffix);
		Node->Time.Connect(0, Phase);
		Node->Speed.Connect(0, Motion);
		Node->Coordinate.Connect(0, Sources.Zero);
		Node->bFractionalPart = bFractional;
		return Node;
	};
	auto* Result = AddNode<UMaterialExpressionIf>(Material, Prefix + TEXT("_Motion"));
	Result->A.Connect(4, Motion);
	Result->ConstB = 0.5f;
	Result->ALessThanB.Connect(0, Pan(TEXT("_Pan"), false));
	Result->AGreaterThanB.Connect(0, Pan(TEXT("_PanFrac"), true));
	auto* Gain = AddNode<UMaterialExpressionAppendVector>(Material, Prefix + TEXT("_Gain"));
	Gain->A.Connect(1, Settings);
	Gain->B.Connect(2, Settings);
	auto* Delta = AddNode<UMaterialExpressionMultiply>(Material, Prefix + TEXT("_Delta"));
	Delta->A.Connect(0, Result);
	Delta->B.Connect(0, Gain);
	return Delta;
}

UMaterialExpression* TransformUV(UMaterial& Material, int32 Role, const FUVSources& Sources)
{
	const TCHAR* Name = TransformParameters[Role];
	const FString Prefix(Name);
	auto* UV = BlendUV(Material, Role, Sources);
	auto* Values = CoordinateVector(Material, Name, DefaultTransform(Role));
	auto* Scale = AddNode<UMaterialExpressionAppendVector>(Material, Prefix + TEXT("_Scale"));
	auto* Offset = AddNode<UMaterialExpressionAppendVector>(Material, Prefix + TEXT("_Offset"));
	Scale->A.Connect(1, Values);
	Scale->B.Connect(2, Values);
	Offset->A.Connect(3, Values);
	Offset->B.Connect(4, Values);
	auto* Product = AddNode<UMaterialExpressionMultiply>(Material, Prefix + TEXT("_Product"));
	Product->A.Connect(0, UV);
	Product->B.Connect(0, Scale);
	auto* Sum = AddNode<UMaterialExpressionAdd>(Material, Prefix + TEXT("_Sum"));
	Sum->A.Connect(0, Product);
	Sum->B.Connect(0, Offset);

	// Preserve the order of nested panners. Each wraps its own
	// displacement before applying the scale of any enclosing expression.
	for (int32 Slot = 0; Slot < MaxUVPans; ++Slot)
	{
		auto* Step = AddNode<UMaterialExpressionAdd>(Material, Prefix + FString::Printf(TEXT("_Pan%d"), Slot));
		Step->A.Connect(0, Sum);
		Step->B.Connect(0, PanOffset(Material, Role, Slot, Sources));
		Sum = Step;
	}
	return Sum;
}

bool ValidateBindings(const UMaterial& Material, const FSurfaceInputs& Inputs, uint8 Bound, uint16 SamplerMask,
                      UTexture* const (&ExpectedTextures)[TextureRoleCount])
{
	bool bControlsValid = true;
	Inputs.ForEachControl(
	    [&](const TCHAR* Name, const FLinearColor& Expected)
	    {
		    FLinearColor Value;
		    if (!Material.GetVectorParameterValue(FHashedMaterialParameterInfo(Name), Value) || Value != Expected)
		    {
			    UE_LOG(LogModVirtualSurfaceCook, Error, TEXT("Missing or invalid transform parameter %s on %s."), Name,
			           *Material.GetPathName());
			    bControlsValid = false;
		    }
	    });
	if (!bControlsValid)
	{
		return false;
	}
	// A matching texture count alone cannot detect a stale parameter
	// or an unchanged binding in the wrong role after duplication.
	const auto References = Material.GetReferencedTextures();
	if (References.Num() != FMath::CountBits(uint64(Bound)))
	{
		return false;
	}
	for (int32 Role = 0; Role < TextureRoleCount; ++Role)
	{
		if (!(Bound & (1u << Role)))
		{
			continue;
		}
		const TCHAR* Name = Samples[Role].Name;
		UTexture* Actual = nullptr;
		if (!Material.GetTextureParameterValue(FHashedMaterialParameterInfo(Name), Actual) || !IsValid(Actual) ||
		    Actual != ExpectedTextures[Role] || !Actual->IsA<UTexture2D>() ||
		    Actual->IsIn(&Material) != (Inputs.Generated[Role] != nullptr) ||
		    bool(Actual->VirtualTextureStreaming) != bool(SamplerMask & (1u << Role)) ||
		    !References.ContainsByPredicate([Actual](const TObjectPtr<UObject>& Ref) { return Ref.Get() == Actual; }))
		{
			UE_LOG(LogModVirtualSurfaceCook, Error, TEXT("Invalid cached texture binding %s on %s."), Name,
			       *Material.GetPathName());
			return false;
		}
	}
	return true;
}

// SpeedTree reads its own vertex UVs and is incompatible with the GPU
// skinning vertex factory. Change only the generated static mesh copy.
void ApplySpeedTree(UMaterial& Material)
{
	Material.bUsedWithSkeletalMesh = false;
	Material.bUsedWithMorphTargets = false;
	Material.bUsedWithClothing = false;
	Material.bUsedWithInstancedStaticMeshes = true;
	Material.bAutomaticallySetUsageInEditor = false;
	auto* Values = CoordinateVector(Material, TransformParameters[TreeControl], DefaultTransform(TreeControl));
	auto* Bend = CoordinateVector(Material, TransformParameters[TreeBend], DefaultTransform(TreeBend));
	auto Tree = [&](const FString& Name, bool bAccurate, bool bBend)
	{
		auto* Node = AddNode<UMaterialExpressionSpeedTree>(Material, Name);
		Node->GeometryInput.Connect(1, Values);
		Node->WindInput.Connect(2, Values);
		Node->LODInput.Connect(3, Values);
		if (bBend)
		{
			Node->ExtraBendWS.Connect(0, Bend);
		}
		// The shared facing test below owns billboard rejection.
		Node->BillboardThreshold = 1.f;
		Node->bAccurateWindVelocities = bAccurate;
		return Node;
	};
	// UE normalizes the displaced vertex when Extra Bend is connected,
	// even at zero strength. Keep the native disconnected path as well.
	auto Wind = [&](const FString& Prefix, bool bAccurate)
	{
		auto* Select = AddNode<UMaterialExpressionIf>(Material, Prefix + TEXT("_Bending"));
		Select->A.Connect(4, Bend);
		Select->ConstB = 0.5f;
		Select->ALessThanB.Connect(0, Tree(Prefix, bAccurate, false));
		Select->AGreaterThanB.Connect(0, Tree(Prefix + TEXT("_Extra"), bAccurate, true));
		return Select;
	};
	auto* Current = Wind(TEXT("UMF_CurrentWind"), false);
	auto* Previous = AddNode<UMaterialExpressionIf>(Material, TEXT("UMF_PreviousWind"));
	Previous->A.Connect(4, Values);
	Previous->ConstB = 0.5f;
	Previous->ALessThanB.Connect(0, Current);
	Previous->AGreaterThanB.Connect(0, Wind(TEXT("UMF_AccurateWind"), true));
	auto* Offset = AddNode<UMaterialExpressionPreviousFrameSwitch>(Material, TEXT("UMF_WindOffset"));
	Offset->CurrentFrame.Connect(0, Current);
	Offset->PreviousFrame.Connect(0, Previous);
	static_assert(STG_Billboard == 4);
	auto* Facing = CoordinateVector(Material, TransformParameters[TreeFacing], DefaultTransform(TreeFacing));
	auto* Test = AddNode<UMaterialExpressionCustom>(Material, TEXT("UMF_BillboardTest"));
	Test->Code = BillboardTest;
	Test->OutputType = CMOT_Float1;
	Test->Inputs.SetNum(2);
	Test->Inputs[0].InputName = TEXT("TreeGeometry");
	Test->Inputs[0].Input.Connect(1, Values);
	Test->Inputs[1].InputName = TEXT("TreeThreshold");
	Test->Inputs[1].Input.Connect(1, Facing);
	Test->RebuildOutputs();

	// A rejected triangle also fails the native zero-threshold test.
	// Let UE collapse it in mesh space without bending the collapsed
	// position, preserving per-instance transforms and vertex factories.
	auto* Hidden = AddNode<UMaterialExpressionSpeedTree>(Material, TEXT("UMF_HiddenBillboard"));
	Hidden->GeometryType = STG_Billboard;
	Hidden->WindType = STW_None;
	Hidden->LODType = STLOD_Pop;
	Hidden->BillboardThreshold = 0.f;
	auto* Visible = AddNode<UMaterialExpressionIf>(Material, TEXT("UMF_BillboardOffset"));
	Visible->A.Connect(0, Test);
	Visible->ConstB = 0.5f;
	Visible->ALessThanB.Connect(0, Offset);
	Visible->AGreaterThanB.Connect(0, Hidden);
	auto& Output = Material.GetEditorOnlyData()->WorldPositionOffset;
	Output.UseConstant = false;
	Output.Connect(0, Visible);
}

// Use the original sample before tinting. UE owns the clip threshold,
// sample coverage and depth pass for the resulting raw mask.
void ApplyOpacityMask(UMaterial& Material, UMaterialExpressionTextureSampleParameter2D& Source,
                      UMaterialExpressionTextureSampleParameter2D* Packed,
                      UMaterialExpressionTextureSampleParameter2D* Glow)
{
	UMaterialExpression* Input = &Source;
	int32 OutputIndex = 5;
	if (Packed || Glow)
	{
		auto* Choice = CoordinateVector(Material, TransformParameters[PackedMask], DefaultTransform(PackedMask));
		auto Choose = [&](UMaterialExpressionTextureSampleParameter2D* Sample, int32 Lane, const TCHAR* Name)
		{
			if (Sample)
			{
				auto* Select = AddNode<UMaterialExpressionIf>(Material, Name);
				Select->A.Connect(Lane, Choice);
				Select->ConstB = 0.5f;
				Select->ALessThanB.Connect(OutputIndex, Input);
				Select->AGreaterThanB.Connect(5, Sample);
				Input = Select;
				OutputIndex = 0;
			}
		};
		Choose(Packed, 1, TEXT("UMF_MaskSource"));
		Choose(Glow, 2, TEXT("UMF_EmissionMaskSource"));
	}
	auto Project = [&](int32 Index)
	{
		const TCHAR* Name = TransformParameters[Index];
		auto* Weights = CoordinateVector(Material, Name, DefaultTransform(Index));
		auto* RGBA = AddNode<UMaterialExpressionAppendVector>(Material, FString(Name) + TEXT("_RGBA"));
		RGBA->A.Connect(0, Weights);
		RGBA->B.Connect(4, Weights);
		auto* Weighted = AddNode<UMaterialExpressionDotProduct>(Material, FString(Name) + TEXT("_Dot"));
		Weighted->A.Connect(OutputIndex, Input);
		Weighted->B.Connect(0, RGBA);
		return Weighted;
	};
	// Keep the interpolation and final gain after the dot products.
	// Reassociating these can flip pixels at a coverage boundary.
	auto* Settings = CoordinateVector(Material, TransformParameters[MaskSettings], DefaultTransform(MaskSettings));
	auto* Target = AddNode<UMaterialExpressionAdd>(Material, TEXT("UMF_MaskSecond"));
	Target->A.Connect(0, Project(MaskTarget));
	Target->B.Connect(2, Settings);
	auto* Blend = AddNode<UMaterialExpressionLinearInterpolate>(Material, TEXT("UMF_MaskBlend"));
	Blend->A.Connect(0, Project(MaskWeights));
	Blend->B.Connect(0, Target);
	Blend->Alpha.Connect(1, Settings);
	auto* Scale = AddNode<UMaterialExpressionMultiply>(Material, TEXT("UMF_MaskScale"));
	Scale->A.Connect(0, Blend);
	Scale->B.Connect(3, Settings);
	auto* Mask = AddNode<UMaterialExpressionAdd>(Material, TEXT("UMF_OpacityMask"));
	Mask->A.Connect(0, Scale);
	Mask->B.Connect(4, Settings);
	auto& Output = Material.GetEditorOnlyData()->OpacityMask;
	Output.UseConstant = false;
	Output.Connect(0, Mask);
}

// Both solid and textured templates already expose the author's raw
// mask here. The generated shader clips the signed result at zero.
// Alpha-to-coverage requires a different normalization and render state.
bool ApplyClipValue(UMaterial& Material, bool bCoverage)
{
	auto& Mask = Material.GetEditorOnlyData()->OpacityMask;
	if (Material.BlendMode != BLEND_Masked || (bCoverage && Material.MaterialDomain != MD_Surface) ||
	    Mask.UseConstant || !Mask.Expression)
	{
		return false;
	}
	auto* Threshold = CoordinateVector(Material, TransformParameters[MaskClip], DefaultTransform(MaskClip));
	auto* Difference = AddNode<UMaterialExpressionCustom>(Material, TEXT("UMF_MaskDifference"));
	Difference->Code = bCoverage ? MaskCoverage : MaskDifference;
	Difference->OutputType = CMOT_Float1;
	Difference->Inputs.SetNum(2);
	Difference->Inputs[0].InputName = TEXT("RawMask");
	Difference->Inputs[0].Input = Mask;
	Difference->Inputs[1].InputName = TEXT("MaskThreshold");
	Difference->Inputs[1].Input.Connect(1, Threshold);
	Difference->RebuildOutputs();
	Material.bUseAlphaToCoverage = bCoverage;
	Material.OpacityMaskClipValue = 0.f;
	Mask.Connect(0, Difference);
	return true;
}

// Preserve the original tint and alpha expressions on the primary branch.
// Independent emissive UVs never replace the base or its coverage sample.
bool ApplyLighting(UMaterial& Material, const FTextureSurface& Recipe,
                   UMaterialExpressionTextureSampleParameter2D* Sample,
                   UMaterialExpressionTextureSampleParameter2D* Glow)
{
	auto& Data = *Material.GetEditorOnlyData();
	if (Recipe.LightingMask() & (1ull << TintSample))
	{
		UMaterialExpressionVectorParameter* Tint = nullptr;
		for (UMaterialExpression* Expression : Material.GetExpressions())
		{
			auto* Param = Cast<UMaterialExpressionVectorParameter>(Expression);
			if (Param && Param->ParameterName == TEXT("Color"))
			{
				if (Tint)
				{
					return false;
				}
				Tint = Param;
			}
		}
		auto& Pin = Recipe.bLit ? Data.BaseColor : Data.EmissiveColor;
		if (!Tint || !Pin.Expression || Pin.UseConstant || !Sample)
		{
			return false;
		}
		auto* Choice = CoordinateVector(Material, TransformParameters[TintSample], DefaultTransform(TintSample));
		auto* Select = AddNode<UMaterialExpressionIf>(Material, TEXT("UMF_TintSource"));
		Select->A.Connect(1, Choice);
		Select->ConstB = 0.5f;
		Select->AGreaterThanB = Pin;
		if (Glow && !Recipe.bLit)
		{
			auto* Product = AddNode<UMaterialExpressionMultiply>(Material, TEXT("UMF_EmissionProduct"));
			Product->A.Connect(0, Glow);
			Product->B.Connect(0, Tint);
			Select->ALessThanB.Connect(0, Product);
		}
		else
		{
			Select->ALessThanB.Connect(0, Tint);
		}
		Pin.Connect(0, Select);
	}
	if (Recipe.bLit)
	{
		if (Data.EmissiveColor.Expression || Data.EmissiveColor.UseConstant)
		{
			return false;
		}
		auto* Emission = CoordinateVector(Material, TransformParameters[LitEmission], DefaultTransform(LitEmission));
		UMaterialExpression* Output = Emission;
		if (Sample)
		{
			auto* Product = AddNode<UMaterialExpressionMultiply>(Material, TEXT("UMF_LitEmissionProduct"));
			Product->A.Connect(0, Glow ? Glow : Sample);
			Product->B.Connect(0, Emission);
			auto* Select = AddNode<UMaterialExpressionIf>(Material, TEXT("UMF_LitEmissionSource"));
			Select->A.Connect(4, Emission);
			Select->ConstB = 0.5f;
			Select->AGreaterThanB.Connect(0, Product);
			Select->ALessThanB.Connect(0, Emission);
			Output = Select;
		}
		Data.EmissiveColor.Connect(0, Output);
	}
	return true;
}

bool PrepareSurface(UMaterial& Material, const UMaterial& Base, const FTextureSurface& Recipe, uint16 SamplerMask)
{
	static_assert(UE_ARRAY_COUNT(TransformParameters) == TransformCount);
	static_assert(UE_ARRAY_COUNT(Samples) == TextureRoleCount);
	FUVSources Sources;
	FSurfaceInputs Inputs;
	if (!Inputs.Read(Base, Recipe, SamplerMask))
	{
		return false;
	}
	if (SamplerMask & TreeSampler)
	{
		ApplySpeedTree(Material);
	}
	if (Inputs.Controls & ~(TreeControls | MaskControls | LightingControls | (1ull << MaskClip)))
	{
		Sources.Build(Material, Recipe.UVChannelCount());
		// Avoid rounding the clock to half precision before fmod on mobile.
		if (Material.FloatPrecisionMode != MFPM_Full)
		{
			Material.FloatPrecisionMode = MFPM_Full_MaterialExpressionOnly;
		}
	}
	UMaterialExpression* Coordinates[UE_ARRAY_COUNT(Samples)]{};
	for (int32 Role = 0; Role < UE_ARRAY_COUNT(Samples); ++Role)
	{
		if (Role == 0 && Inputs.bAtlas)
		{
			Coordinates[Role] = CoordinateVector(Material, AtlasCoordinates, AtlasUV);
		}
		else if (Recipe.ActiveRoles(SamplerMask) & (1u << Role))
		{
			Coordinates[Role] = TransformUV(Material, Role, Sources);
		}
	}
	// Bind extra roles on the generated copy before checking all inputs.
	for (int32 Role : {CoverageRole, EmissionRole})
	{
		if (Recipe.ActiveRoles(SamplerMask) & (1u << Role))
		{
			const TCHAR* Name = Samples[Role].Name;
			auto* Node = AddNode<UMaterialExpressionTextureSampleParameter2D>(Material, Name);
			Node->ParameterName = Name;
			Node->ExpressionGUID = FGuid::NewDeterministicGuid(Node->GetPathName(), 1);
		}
	}
	UMaterialExpressionTextureSampleParameter2D* Bindings[TextureRoleCount]{};
	uint8 Bound = 0;
	UTexture* ExpectedTextures[TextureRoleCount]{};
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
		if (Role == INDEX_NONE || !Coordinates[Role] || (Bound & (1u << Role)))
		{
			return false;
		}
		Bound |= 1u << Role;
		Bindings[Role] = Node;
		Node->Coordinates.Connect(0, Coordinates[Role]);
		const bool bAtlas = Role == 0 && Inputs.bAtlas;
		if (bAtlas)
		{
			// Match CurveAtlasRowParameter's linear clamped sample. The
			// preshader supplies time and the normalized center of the row.
			Node->Coordinates.Mask = Node->Coordinates.MaskR = Node->Coordinates.MaskG = 1;
			Node->Coordinates.MaskB = Node->Coordinates.MaskA = 0;
			Node->SamplerSource = SSM_Clamp_WorldGroupSettings;
			Node->AutomaticViewMipBias = false;
		}
		if (const FSample* Sample = Inputs.Generated[Role])
		{
			Node->Texture = CreateDefault(Material, *Sample);
			Node->SamplerType = Sample->Sampler;
			if (UMaterialExpressionTextureBase::GetSamplerTypeForTexture(Node->Texture) != Sample->Sampler)
			{
				return false;
			}
		}
		else if (Node->Texture.Get() != Inputs.Retained[Role])
		{
			return false;
		}
		ExpectedTextures[Role] = Node->Texture.Get();
	}
	if (Bound != Recipe.ActiveRoles(SamplerMask))
	{
		return false;
	}
	if ((Inputs.Controls & LightingControls) && !ApplyLighting(Material, Recipe, Bindings[0], Bindings[EmissionRole]))
	{
		return false;
	}
	if (Inputs.Controls & MaskControls)
	{
		auto* Source = Bindings[(SamplerMask & CoverageSampler) ? CoverageRole : 0];
		if (!Source || !Recipe.bSampleAlpha || Material.BlendMode != BLEND_Masked)
		{
			return false;
		}
		const bool bSelect = (Inputs.Controls & (1ull << PackedMask)) != 0;
		ApplyOpacityMask(Material, *Source, bSelect ? Bindings[2] : nullptr,
		                 bSelect ? Bindings[EmissionRole] : nullptr);
	}
	if ((Inputs.Controls & (1ull << MaskClip)) && !ApplyClipValue(Material, (SamplerMask & AlphaToCoverage) != 0))
	{
		return false;
	}
	Material.StateId = Inputs.StateId;
	Material.UpdateCachedExpressionData();
	return ValidateBindings(Material, Inputs, Bound, SamplerMask, ExpectedTextures);
}
// Match the renderer paths used by FProgram::SamplerMask. Query each
// target separately so one target's virtual texture support does not
// enable virtual coverage variants on a different target.
bool UsesCoverage(const ITargetPlatform& Target)
{
	TArray<FName> Formats;
	Target.GetAllTargetedShaderFormats(Formats);
	for (FName Format : Formats)
	{
		const EShaderPlatform Platform = ShaderFormatToLegacyShaderPlatform(Format);
		if (Platform != SP_NumPlatforms && FDataDrivenShaderPlatformInfo::IsValid(Platform) &&
		    (GetMaxSupportedFeatureLevel(Platform) == ERHIFeatureLevel::ES3_1 || IsForwardShadingEnabled(Platform)))
		{
			return true;
		}
	}
	return false;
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
		if (!Recipe || !Recipe->SupportsSamplerMask(TransformedSampler) || !HostContent::IsEnabled())
		{
			return false;
		}
		for (const ITargetPlatform* Target : GetTargetPlatformManagerRef().GetActiveTargetPlatforms())
		{
			if (Target && !Target->HasEditorOnlyData() && !Target->IsServerOnly())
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
			bool bVirtual = false;
			bool bCoverage = false;
			bool bVirtualCoverage = false;
			for (const ITargetPlatform* Target : GetTargetPlatformManagerRef().GetActiveTargetPlatforms())
			{
				if (!Target || Target->HasEditorOnlyData() || Target->IsServerOnly())
				{
					continue;
				}
				const bool bTargetVirtual = UTexture::IsVirtualTexturingEnabled(Target);
				const bool bTargetCoverage =
				    Recipe->SupportsSamplerMask(AlphaToCoverage) && VirtualSurfaceCook::UsesCoverage(*Target);
				bVirtual |= bTargetVirtual;
				bCoverage |= bTargetCoverage;
				bVirtualCoverage |= bTargetVirtual && bTargetCoverage;
			}
			for (uint16 Mask = 1; Mask <= LastSamplerMask; ++Mask)
			{
				const bool bHasCoverage = (Mask & AlphaToCoverage) != 0;
				if (!Recipe->SupportsSamplerMask(Mask) || (bHasCoverage && !bCoverage) ||
				    ((Mask & VirtualRoles) && !(bHasCoverage ? bVirtualCoverage : bVirtual)))
				{
					continue;
				}
				VirtualSurfaceCook::FSurfaceInputs Inputs;
				if (!Inputs.Read(Material, *Recipe, Mask))
				{
					return {};
				}
				auto& Entry = Packages.AddDefaulted_GetRef();
				Entry.RelativePath = SurfaceVariantName(Mask);
				Entry.SetCreateAsMap(false);
				Inputs.AddDependencies(Entry.PackageDependencies);
				Entry.GenerationHash = FBlake3::HashBuffer(&Inputs.StateId, sizeof(Inputs.StateId));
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
		uint16 Mask = 0;
		const FString Path = Target->Package->GetName() + TEXT(".") + Leaf;
		const uint8 Id = FindSurfaceOwner(Path, Mask);
		const auto* Recipe = TextureSurface(TextureSurfaceId(Base->GetPathName()));
		if (!Id || !Mask || !Recipe || TextureSurface(Id) != Recipe || Leaf != SurfaceVariantName(Mask) ||
		    Path != SurfaceOwnerPath(*Recipe, Mask))
		{
			return false;
		}
		UMaterial* Material = DuplicateObject<UMaterial>(Base, Target->Package, FName(*Leaf));
		if (!Material || !Material->IsAsset() || Material->GetOuter() != Target->Package ||
		    !VirtualSurfaceCook::PrepareSurface(*Material, *Base, *Recipe, Mask))
		{
			UE_LOG(LogModVirtualSurfaceCook, Error,
			       TEXT("Cannot prepare surface sampler and transform bindings for %s."), *Target->Package->GetName());
			return false;
		}
		return true;
	}
};

REGISTER_COOKPACKAGE_SPLITTER(FVirtualSurfaceSplitter, UMaterial);
} // namespace Mod::ExportCodeGenerator
