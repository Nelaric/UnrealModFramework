// Copyright (c) 2026 Nelaric Contributors
/** @file ModSurfaceCompiler.cpp
 * @brief Compiles lit and emissive inputs without choosing a target RHI.
 */
#include "ModSurfaceCompiler.h"
#include "ModMaterialTemplate.h"
#include "ModSurfaceFunctions.h"

#include "Material/ModMaterialProgram.h"
#include "Material/ModSurfaceProgram.h"
#include "Material/ModTextureSurfaces.h"

#include "Engine/EngineTypes.h"
#include "Engine/Texture2D.h"
#include "MaterialCachedData.h"
#include "MaterialDomain.h"
#include "Materials/MaterialAttributeDefinitionMap.h"
#include "Materials/MaterialExpressionAbs.h"
#include "Materials/MaterialExpressionAdd.h"
#include "Materials/MaterialExpressionAppendVector.h"
#include "Materials/MaterialExpressionArctangent.h"
#include "Materials/MaterialExpressionCeil.h"
#include "Materials/MaterialExpressionClamp.h"
#include "Materials/MaterialExpressionComponentMask.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionConstantBiasScale.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionDesaturation.h"
#include "Materials/MaterialExpressionInverseLinearInterpolate.h"
#include "Materials/MaterialExpressionPower.h"
#include "Materials/MaterialExpressionSmoothStep.h"
#include "Materials/MaterialExpressionStep.h"
#include "Materials/MaterialExpressionConstant2Vector.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Materials/MaterialExpressionConstant4Vector.h"
#include "Materials/MaterialExpressionCosine.h"
#include "Materials/MaterialExpressionCrossProduct.h"
#include "Materials/MaterialExpressionDistance.h"
#include "Materials/MaterialExpressionDivide.h"
#include "Materials/MaterialExpressionDotProduct.h"
#include "Materials/MaterialExpressionFeatureLevelSwitch.h"
#include "Materials/MaterialExpressionFloor.h"
#include "Materials/MaterialExpressionFunctionInput.h"
#include "Materials/MaterialExpressionMaterialFunctionCall.h"
#include "Materials/MaterialExpressionFmod.h"
#include "Materials/MaterialExpressionFrac.h"
#include "Materials/MaterialExpressionLength.h"
#include "Materials/MaterialExpressionLinearInterpolate.h"
#include "Materials/MaterialExpressionMax.h"
#include "Materials/MaterialExpressionMin.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionNamedReroute.h"
#include "Materials/MaterialExpressionNormalize.h"
#include "Materials/MaterialExpressionReroute.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Materials/MaterialExpressionOneMinus.h"
#include "Materials/MaterialExpressionQualitySwitch.h"
#include "Materials/MaterialExpressionShadingPathSwitch.h"
#include "Materials/MaterialExpressionVirtualTextureFeatureSwitch.h"
#include "Materials/MaterialExpressionRound.h"
#include "Materials/MaterialExpressionSaturate.h"
#include "Curves/CurveLinearColorAtlas.h"
#include "Curves/CurveLinearColor.h"
#include "Materials/MaterialExpressionCurveAtlasRowParameter.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionPanner.h"
#include "Materials/MaterialExpressionSpeedTree.h"
#include "Materials/MaterialExpressionTime.h"
#include "Materials/MaterialExpressionSign.h"
#include "Materials/MaterialExpressionSine.h"
#include "Materials/MaterialExpressionSquareRoot.h"
#include "Materials/MaterialExpressionSubtract.h"
#include "Materials/MaterialExpressionTextureObject.h"
#include "Materials/MaterialExpressionTextureObjectParameter.h"
#include "Materials/MaterialExpressionTextureSample.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "Materials/MaterialExpressionTruncate.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

#include <cfloat>

namespace Mod::Editor
{
namespace SurfaceCompilation
{
using namespace ModContent::SurfaceIR;

// This is the complete set of other material inputs in UE 5.6.
// A hidden connection or a constant override still affects compilation.
bool OnlySurfaceInputs(const UMaterialEditorOnlyData& Data, bool bUnlit, bool bAdditive, bool bMasked = false,
                       bool bNormal = false, bool bORM = false, bool bTree = false, bool bLighting = false)
{
	const auto Empty = [](const auto& Pin) { return !Pin.Expression && !Pin.UseConstant; };
	if (!bLighting && (bUnlit ? (!Empty(Data.BaseColor) || !Empty(Data.Roughness)) : !Empty(Data.EmissiveColor)))
	{
		return false;
	}
	for (const auto& UV : Data.CustomizedUVs)
	{
		if (!Empty(UV))
		{
			return false;
		}
	}
	return !Data.MaterialAttributes.Expression && (bORM || Empty(Data.Metallic)) && Empty(Data.Specular) &&
	       Empty(Data.Anisotropy) && (bNormal || Empty(Data.Normal)) && Empty(Data.Tangent) &&
	       (bAdditive || Empty(Data.Opacity)) && (bMasked || Empty(Data.OpacityMask)) &&
	       (bTree || Empty(Data.WorldPositionOffset)) && Empty(Data.Displacement) && Empty(Data.SubsurfaceColor) &&
	       Empty(Data.ClearCoat) && Empty(Data.ClearCoatRoughness) && (bORM || Empty(Data.AmbientOcclusion)) &&
	       Empty(Data.Refraction) && Empty(Data.PixelDepthOffset) && Empty(Data.ShadingModelFromMaterialExpression) &&
	       Empty(Data.SurfaceThickness) && Empty(Data.FrontMaterial);
}

bool IsSurface(const UMaterial& Material, bool bUnlit, bool bAdditive)
{
	if (bAdditive && (!bUnlit || Material.TranslucencyPass != MTP_BeforeDOF ||
	                  Material.TranslucencyLightingMode != TLM_VolumetricNonDirectional || Material.bWriteOnlyAlpha ||
	                  Material.bUsesDistortion))
	{
		return false;
	}
	const EBlendMode Blend = bAdditive ? BLEND_Additive : BLEND_Opaque;
	const EMaterialShadingModel Shading = bUnlit ? MSM_Unlit : MSM_DefaultLit;
	return Material.MaterialDomain == MD_Surface && Material.BlendMode == Blend && Material.GetBlendMode() == Blend &&
	       Material.IsTwoSided() == bAdditive &&
	       Material.GetShadingModels().GetShadingModelField() == (1u << Shading) &&
	       !Material.IsShadingModelFromMaterialExpression() && !Material.bUseMaterialAttributes &&
	       !Material.bEnableExecWire && !Material.bUsedAsSpecialEngineMaterial && !Material.bIsSky &&
	       !Material.Wireframe && !Material.bFullyRough && !Material.bEnableTessellation && !Material.bIsThinSurface &&
	       !Material.DitheredLODTransition && !Material.DitherOpacityMask && !Material.bHasPixelAnimation &&
	       !Material.bDisableDepthTest && !Material.bCastDynamicShadowAsMasked && !Material.bEnableDisplacementFade &&
	       !Material.NumCustomizedUVs && Material.IsEditorOnlyDataValid() &&
	       Material.GetReferencedTextureCollections().IsEmpty() &&
	       OnlySurfaceInputs(*Material.GetEditorOnlyData(), bUnlit, bAdditive);
}

/// Translucent shaders can write depth, velocity and fog even with
/// only emissive and opacity connected.
bool CompatibleAdditiveSettings(const UMaterial& Source, const UMaterial& Template)
{
	return Source.bAllowNegativeEmissiveColor == Template.bAllowNegativeEmissiveColor &&
	       Source.bEnableResponsiveAA == Template.bEnableResponsiveAA &&
	       Source.bEnableMobileSeparateTranslucency == Template.bEnableMobileSeparateTranslucency &&
	       Source.bScreenSpaceReflections == Template.bScreenSpaceReflections &&
	       Source.bContactShadows == Template.bContactShadows &&
	       Source.bUseTranslucencyVertexFog == Template.bUseTranslucencyVertexFog &&
	       Source.bApplyCloudFogging == Template.bApplyCloudFogging &&
	       Source.bComputeFogPerPixel == Template.bComputeFogPerPixel &&
	       Source.bOutputTranslucentVelocity == Template.bOutputTranslucentVelocity &&
	       Source.bIsTranslucencyVelocityFromDepth == Template.bIsTranslucencyVelocityFromDepth &&
	       Source.AllowTranslucentCustomDepthWrites == Template.AllowTranslucentCustomDepthWrites &&
	       Source.bAllowFrontLayerTranslucency == Template.bAllowFrontLayerTranslucency &&
	       Source.bAllowTranslucentLocalLightShadow == Template.bAllowTranslucentLocalLightShadow;
}

bool CompatibleSettings(const UMaterial& Source, const UMaterial& Template, bool bLibrary = false)
{
	// A host may carry extra vertex factories. Never assume that a
	// requested one is supported just because the pixel inputs match.
	for (int32 I = 0; !bLibrary && I < MATUSAGE_MAX; ++I)
	{
		const auto Usage = static_cast<EMaterialUsage>(I);
		if (Source.GetUsageByFlag(Usage) && !Template.GetUsageByFlag(Usage))
		{
			return false;
		}
	}
	return (Source.BlendMode != BLEND_Additive || CompatibleAdditiveSettings(Source, Template)) &&
	       Source.MaterialDecalResponse == Template.MaterialDecalResponse &&
	       Source.FloatPrecisionMode == Template.FloatPrecisionMode && Source.ShadingRate == Template.ShadingRate &&
	       Source.bAllowVariableRateShading == Template.bAllowVariableRateShading &&
	       Source.bUseLightmapDirectionality == Template.bUseLightmapDirectionality &&
	       ((bLibrary && Source.MaterialDomain == MD_Surface) ||
	        Source.bUseAlphaToCoverage == Template.bUseAlphaToCoverage) &&
	       Source.bForwardRenderUsePreintegratedGFForSimpleIBL ==
	           Template.bForwardRenderUsePreintegratedGFForSimpleIBL &&
	       Source.bUseHQForwardReflections == Template.bUseHQForwardReflections &&
	       Source.bForwardBlendsSkyLightCubemaps == Template.bForwardBlendsSkyLightCubemaps &&
	       Source.bUsePlanarForwardReflections == Template.bUsePlanarForwardReflections &&
	       Source.bNormalCurvatureToRoughness == Template.bNormalCurvatureToRoughness &&
	       Source.bTangentSpaceNormal == Template.bTangentSpaceNormal &&
	       Source.bCastRayTracedShadows == Template.bCastRayTracedShadows &&
	       Source.bUseEmissiveForDynamicAreaLighting == Template.bUseEmissiveForDynamicAreaLighting &&
	       Source.bSubstrateRoughnessTracking == Template.bSubstrateRoughnessTracking;
}

template <typename T> const T* Exact(const UMaterialExpression* Expression)
{
	return Expression && Expression->GetClass() == T::StaticClass() ? static_cast<const T*>(Expression) : nullptr;
}

bool FullOutput(const FExpressionInput& Input)
{
	if (Input.OutputIndex != 0)
	{
		return false;
	}
	if (!Input.Mask)
	{
		return !Input.MaskR && !Input.MaskG && !Input.MaskB && !Input.MaskA;
	}
	const bool bRGB = Exact<UMaterialExpressionConstant3Vector>(Input.Expression) ||
	                  Exact<UMaterialExpressionVectorParameter>(Input.Expression) ||
	                  Exact<UMaterialExpressionTextureSample>(Input.Expression) ||
	                  Exact<UMaterialExpressionTextureSampleParameter2D>(Input.Expression);
	const bool bRGBA = Exact<UMaterialExpressionConstant4Vector>(Input.Expression) != nullptr;
	return (bRGB || bRGBA) && Input.Mask == 1 && Input.MaskR == 1 && Input.MaskG == 1 && Input.MaskB == 1 &&
	       Input.MaskA == (bRGBA ? 1 : 0);
}

// Exact engine templates sample one ordinary texture. A library recipe
// can use independent virtual samplers and checked UV0 transforms.
const UTexture* SampleTexture(const UMaterial& Material, const FExpressionInput& Pin, bool bLibrarySample = false,
                              EMaterialSamplerType Required = SAMPLERTYPE_Color,
                              const UMaterialExpressionTextureBase* Object = nullptr)
{
	const auto References = Material.GetReferencedTextures();
	if (!IsValid(Pin.Expression) || !FullOutput(Pin) || References.IsEmpty() ||
	    (!bLibrarySample && References.Num() != 1))
	{
		return nullptr;
	}

	const UMaterialExpressionTextureSample* Sample = Exact<UMaterialExpressionTextureSampleParameter2D>(Pin.Expression);
	if (!Sample)
	{
		Sample = Exact<UMaterialExpressionTextureSample>(Pin.Expression);
	}
	// When Tex is connected, UE obtains the texture and sampler type
	// from that expression. The sampling options still come from Sample.
	const UMaterialExpressionTextureBase* Source = Object ? Object : Sample;
	if (!Sample || (Sample->Coordinates.Expression && !bLibrarySample) ||
	    bool(Sample->TextureObject.Expression) != bool(Object) || Sample->MipValue.Expression ||
	    Sample->CoordinatesDX.Expression || Sample->CoordinatesDY.Expression ||
	    Sample->AutomaticViewMipBiasValue.Expression ||
	    (!bLibrarySample && !Sample->Coordinates.Expression && Sample->ConstCoordinate != 0) ||
	    Sample->SamplerSource != SSM_FromTextureAsset || Sample->MipValueMode != TMVM_None ||
	    Sample->GatherMode != TGM_None || !Sample->AutomaticViewMipBias)
	{
		return nullptr;
	}

	const UTexture* Texture = Source->Texture.Get();
	// An opacity channel can use either the existing color read or
	// a linear Masks read. Resolve the actual texture object first,
	// including overrides supplied by a material function.
	if (Required == SAMPLERTYPE_MAX && IsValid(Texture))
	{
		Required = Texture->SRGB ? SAMPLERTYPE_Color : SAMPLERTYPE_Masks;
	}
	if (!IsValid(Texture) || Texture->GetClass() != UTexture2D::StaticClass() ||
	    (!bLibrarySample && References[0].Get() != Texture) || bool(Texture->SRGB) != (Required == SAMPLERTYPE_Color) ||
	    Texture->Availability != ETextureAvailability::GPU ||
	    UMaterialExpressionTextureBase::GetSamplerTypeForTexture(Texture, true) != Required ||
	    UMaterialExpressionTextureBase::GetSamplerTypeForTexture(Texture) != Source->SamplerType ||
	    !Texture->IsAsset() || !Texture->HasAnyFlags(RF_Public) ||
	    Texture->HasAnyFlags(RF_Transient | RF_ClassDefaultObject | RF_NeedLoad | RF_NeedPostLoad) ||
	    Texture->GetOutermost()->HasAnyPackageFlags(PKG_EditorOnly | PKG_UncookedOnly | PKG_ContainsMap))
	{
		return nullptr;
	}
	static_assert(uint8(TA_Wrap) == 0);
	if (Texture->VirtualTextureStreaming)
	{
		// The generated recipes use UV0 with wrap addressing. UE always
		// forces wrap for multi-block sources when compiling a virtual read.
		const auto* Image = static_cast<const UTexture2D*>(Texture);
		if (!bLibrarySample ||
		    (Image->Source.GetNumBlocks() == 1 && (Image->AddressX != TA_Wrap || Image->AddressY != TA_Wrap)))
		{
			return nullptr;
		}
	}
	return Texture;
}

const UTexture* DirectTexture(const UMaterial& Material, bool bTemplate)
{
	const auto& Pin = Material.GetEditorOnlyData()->EmissiveColor;
	const auto Expressions = Material.GetExpressions();
	if (Pin.UseConstant || Expressions.Num() != 1 || Expressions[0].Get() != Pin.Expression)
	{
		return nullptr;
	}
	const UTexture* Texture = SampleTexture(Material, Pin);
	if (Texture && bTemplate)
	{
		const auto* Parameter = Exact<UMaterialExpressionTextureSampleParameter2D>(Pin.Expression);
		if (!Parameter || Parameter->ParameterName != TEXT("Texture"))
		{
			return nullptr;
		}
	}
	return Texture;
}

// Each numeric leaf must correspond to a global material binding. Check
// the actual value and primitive source in addition to the name.
bool CaptureParameter(const FMaterialCachedExpressionData& Cache, EMaterialParameterType Type,
                      const UMaterialExpression& Parameter, FString& Name)
{
	const FName Symbol = Parameter.GetParameterName();
	if (Symbol.IsNone() || Symbol == TEXT("SelectionColor"))
	{
		return false;
	}

	FMaterialParameterMetadata Authored;
	FMaterialParameterMetadata Cached;
	if (!Parameter.GetParameterValue(Authored) ||
	    !Cache.GetParameterValue(Type, FHashedMaterialParameterInfo(Symbol), Cached) ||
	    Authored.PrimitiveDataIndex != INDEX_NONE || Cached.PrimitiveDataIndex != INDEX_NONE ||
	    Authored.Value != Cached.Value ||
	    (Cached.ExpressionGuid.IsValid() && Cached.ExpressionGuid != Authored.ExpressionGuid))
	{
		return false;
	}
	Name = Symbol.ToString();
	return true;
}

bool CaptureTextureParameter(const UMaterial& Material, FProgram& Program)
{
	const auto& Cache = Material.GetCachedExpressionData();
	const auto* Parameter =
	    Exact<UMaterialExpressionTextureSampleParameter2D>(Material.GetEditorOnlyData()->EmissiveColor.Expression);
	return Cache.GetNumParameters(EMaterialParameterType::Vector) == 0 &&
	       Cache.GetNumParameters(EMaterialParameterType::Scalar) == 0 &&
	       Cache.GetNumParameters(EMaterialParameterType::Texture) == (Parameter ? 1 : 0) &&
	       (!Parameter ||
	        CaptureParameter(Cache, EMaterialParameterType::Texture, *Parameter, Program.TextureParameter));
}

/// Both the output and input mask must select the tint's alpha.
bool IsTintAlpha(const FExpressionInput& Pin, const UMaterialExpressionVectorParameter& Tint)
{
	if (Pin.Expression != &Tint || Pin.Mask != 1 || Pin.MaskR || Pin.MaskG || Pin.MaskB || Pin.MaskA != 1)
	{
		return false;
	}
	const FExpressionOutput* Output = Pin.Expression->GetOutput(Pin.OutputIndex);
	return Output && Output->Mask == 1 && !Output->MaskR && !Output->MaskG && !Output->MaskB && Output->MaskA == 1;
}

/// Reject unused bindings and dependencies before reading the cache.
bool HasAdditiveBindings(const FMaterialCachedExpressionData& Cache, int32 Textures, bool bParticle = false,
                         bool bInlineFunctions = false)
{
	for (const UClass* External : Cache.ReferencedExternalCodeExpressionClasses)
	{
		if (!bParticle || !External ||
		    External->GetPathName() != TEXT("/Script/Engine.MaterialExpressionParticleColor"))
		{
			return false;
		}
	}
	if (!Cache.EditorOnlyData || Cache.bHasMaterialLayers || (!bInlineFunctions && !Cache.FunctionInfos.IsEmpty()) ||
	    !Cache.ParameterCollectionInfos.IsEmpty() || !Cache.DynamicParameterNames.IsEmpty() ||
	    !Cache.DuplicateParameterErrors.IsEmpty())
	{
		return false;
	}
	for (int32 I = 0; I < NumMaterialParameterTypes; ++I)
	{
		const auto Type = static_cast<EMaterialParameterType>(I);
		// The tint and opacity compiler checks the numeric leaves.
		if (Type == EMaterialParameterType::Vector || Type == EMaterialParameterType::Scalar)
		{
			continue;
		}
		const int32 Expected = Type == EMaterialParameterType::Texture ? Textures : 0;
		if (Cache.GetNumParameters(Type) != Expected)
		{
			return false;
		}
	}
	return true;
}

/** @brief Recognizes the installed additive shader's complete graph.
 * @details A vector override must drive both tint and opacity. A literal
 * tint can instead carry a separate constant opacity in its fourth channel.
 * @param Material Authored surface or installed shader owner.
 * @param Program Receives the sample and exactly one RGBA literal.
 * @return False when a connection or binding cannot survive specialization.
 */
bool CaptureAdditive(const UMaterial& Material, FProgram& Program)
{
	const auto& Data = *Material.GetEditorOnlyData();
	const auto& Emissive = Data.EmissiveColor;
	const auto& Opacity = Data.Opacity;
	const auto Expressions = Material.GetExpressions();
	if (Emissive.UseConstant || !IsValid(Emissive.Expression) || !FullOutput(Emissive) ||
	    !Expressions.Contains(Emissive.Expression))
	{
		return false;
	}
	const auto* Product = Exact<UMaterialExpressionMultiply>(Emissive.Expression);
	if (!Product || !IsValid(Product->A.Expression) || !IsValid(Product->B.Expression) ||
	    !Expressions.Contains(Product->A.Expression) || !Expressions.Contains(Product->B.Expression))
	{
		return false;
	}

	const bool bSampleFirst = Product->A.Expression->IsA<UMaterialExpressionTextureSample>();
	const auto& Sample = bSampleFirst ? Product->A : Product->B;
	const auto& Tint = bSampleFirst ? Product->B : Product->A;
	const UTexture* Texture = SampleTexture(Material, Sample);
	if (!Texture || !FullOutput(Tint))
	{
		return false;
	}
	const auto* TextureParameter = Exact<UMaterialExpressionTextureSampleParameter2D>(Sample.Expression);
	const auto* Vector = Exact<UMaterialExpressionVectorParameter>(Tint.Expression);
	const auto& Cache = Material.GetCachedExpressionData();
	if (!HasAdditiveBindings(Cache, TextureParameter != nullptr) ||
	    Cache.GetNumParameters(EMaterialParameterType::Vector) != (Vector ? 1 : 0) ||
	    Cache.GetNumParameters(EMaterialParameterType::Scalar) != 0 ||
	    (TextureParameter &&
	     !CaptureParameter(Cache, EMaterialParameterType::Texture, *TextureParameter, Program.TextureParameter)))
	{
		return false;
	}

	FNode Color;
	Color.Op = EOperation::RGBA;
	int32 ExpectedExpressions = 3;
	if (Vector)
	{
		if (Vector->bUseCustomPrimitiveData || Opacity.UseConstant || !IsTintAlpha(Opacity, *Vector) ||
		    !CaptureParameter(Cache, EMaterialParameterType::Vector, *Vector, Program.ColorParameter))
		{
			return false;
		}
		Color.Literal = Vector->DefaultValue;
	}
	else
	{
		const auto* Literal = Exact<UMaterialExpressionConstant3Vector>(Tint.Expression);
		if (!Literal)
		{
			return false;
		}
		Color.Literal = Literal->Constant;
		if (Opacity.Expression)
		{
			if (Opacity.UseConstant || !IsValid(Opacity.Expression) || !FullOutput(Opacity) ||
			    !Expressions.Contains(Opacity.Expression))
			{
				return false;
			}
			const auto* Alpha = Exact<UMaterialExpressionConstant>(Opacity.Expression);
			if (!Alpha)
			{
				return false;
			}
			Color.Literal.A = Alpha->R;
			++ExpectedExpressions;
		}
		else
		{
			Color.Literal.A =
			    Opacity.UseConstant ? Opacity.Constant : FMaterialAttributeDefinitionMap::GetDefaultValue(MP_Opacity).X;
		}
	}
	// Distinct classes and membership checks account for every node, including the shared alpha edge.
	if (Expressions.Num() != ExpectedExpressions)
	{
		return false;
	}
	Program.Kind = EKind::AdditiveTexture;
	Program.TexturePath = Texture->GetPathName().ToLower();
	Program.Color = Program.Nodes.Add(Color);
	return true;
}

bool IsTemplateGraph(const UMaterial& Template, EKind Kind)
{
	if (Kind == EKind::AdditiveTexture)
	{
		FProgram Owner;
		return CaptureAdditive(Template, Owner) && Owner.ColorParameter == TEXT("Color") &&
		       Owner.TextureParameter == TEXT("LinearColor") &&
		       Owner.TexturePath == TEXT("/engine/enginematerials/defaultwhitegrid_low.defaultwhitegrid_low");
	}
	if (Kind == EKind::UnlitTexture)
	{
		const UTexture* Default = DirectTexture(Template, true);
		return Default && Default->GetPathName() == TEXT("/Engine/EngineMaterials/DefaultDiffuse.DefaultDiffuse");
	}

	const auto& Data = *Template.GetEditorOnlyData();
	const auto& Pin = Kind == EKind::Lit ? Data.BaseColor : Data.EmissiveColor;
	const auto* Color = Exact<UMaterialExpressionVectorParameter>(Pin.Expression);
	if (!Template.GetReferencedTextures().IsEmpty() || Pin.UseConstant || !Color ||
	    Color->ParameterName != TEXT("Color") || Color->bUseCustomPrimitiveData || !FullOutput(Pin))
	{
		return false;
	}
	const auto Expressions = Template.GetExpressions();
	if (Kind == EKind::UnlitColor)
	{
		return Expressions.Num() == 1 && Expressions[0].Get() == Color;
	}
	const auto* Roughness = Exact<UMaterialExpressionScalarParameter>(Data.Roughness.Expression);
	return Expressions.Num() == 2 && !Data.Roughness.UseConstant && Roughness &&
	       Roughness->ParameterName == TEXT("Roughness") && !Roughness->bUseCustomPrimitiveData &&
	       FullOutput(Data.Roughness);
}

uint8 ChannelBits(bool R, bool G, bool B, bool A)
{
	return (R ? 1 : 0) | (G ? 2 : 0) | (B ? 4 : 0) | (A ? 8 : 0);
}

// A zero mask keeps the normal output, including RGB for a vector
// parameter. Other pins must agree with the expression's own outputs.
bool NumericOutput(const FExpressionInput& Pin, uint8& Mask)
{
	Mask = 0;
	if (FullOutput(Pin))
	{
		return true;
	}
	const FExpressionOutput* Output = Pin.Expression->GetOutput(Pin.OutputIndex);
	if (!Output || Pin.Mask != 1 || (Pin.MaskR | Pin.MaskG | Pin.MaskB | Pin.MaskA) != 1 || Output->Mask != Pin.Mask ||
	    Output->MaskR != Pin.MaskR || Output->MaskG != Pin.MaskG || Output->MaskB != Pin.MaskB ||
	    Output->MaskA != Pin.MaskA)
	{
		return false;
	}

	Mask = ChannelBits(Pin.MaskR != 0, Pin.MaskG != 0, Pin.MaskB != 0, Pin.MaskA != 0);
	if (Exact<UMaterialExpressionConstant2Vector>(Pin.Expression))
	{
		if (Pin.OutputIndex == 0 && Mask == 3)
		{
			Mask = 0;
		}
		return Mask <= 3;
	}
	if (Exact<UMaterialExpressionConstant3Vector>(Pin.Expression))
	{
		return !Pin.MaskA;
	}
	return Exact<UMaterialExpressionConstant4Vector>(Pin.Expression) ||
	       Exact<UMaterialExpressionVectorParameter>(Pin.Expression);
}

// Library shaders use standard engine settings. Usage flags can select
// extra vertex factories, so compare them against the cooked recipe.
bool SupportsUsage(const UMaterial& Material, const FTextureSurface& Recipe)
{
	const bool bTransparent = Recipe.Blend == ESurfaceBlend::Additive || Recipe.Blend == ESurfaceBlend::Translucent;
	for (int32 I = 0; I < MATUSAGE_MAX; ++I)
	{
		const auto Usage = static_cast<EMaterialUsage>(I);
		if (!Material.GetUsageByFlag(Usage) || Usage == MATUSAGE_StaticMesh)
		{
			continue;
		}
		if (!Recipe.bUI && !Recipe.bParticle && !Recipe.bParticleOpacity &&
		    (Usage == MATUSAGE_SkeletalMesh || Usage == MATUSAGE_MorphTargets || Usage == MATUSAGE_SplineMesh ||
		     Usage == MATUSAGE_InstancedStaticMeshes ||
		     ((!bTransparent || Recipe.bHasTexture) && Usage == MATUSAGE_StaticLighting)))
		{
			continue;
		}
		if (!Recipe.bUI && bTransparent &&
		    (Usage == MATUSAGE_NiagaraSprites || Usage == MATUSAGE_NiagaraMeshParticles ||
		     Usage == MATUSAGE_NiagaraRibbons || Usage == MATUSAGE_ParticleSprites || Usage == MATUSAGE_MeshParticles))
		{
			continue;
		}
		return false;
	}
	return true;
}

bool SupportsTranslucency(const UMaterial& Material)
{
	return Material.MaterialDomain == MD_UI ||
	       ((Material.TranslucencyPass == MTP_BeforeDOF || Material.TranslucencyPass == MTP_AfterDOF) &&
	        Material.TranslucencyLightingMode == TLM_VolumetricNonDirectional &&
	        CompatibleAdditiveSettings(Material, *GetDefault<UMaterial>()));
}

// The base material may be exported before any of its instances. Keep
// both inputs only when both sets of vertex factories can draw it.
uint32 BlendInputFlags(const UMaterial& Material, const FTextureSurface& Recipe, bool bSampleAlpha)
{
	if (Recipe.bLit || Recipe.bParticle || Recipe.bParticleOpacity ||
	    Material.GetEditorOnlyData()->WorldPositionOffset.Expression || !SupportsTranslucency(Material))
	{
		return 0;
	}
	const bool bBefore = !Recipe.bUI && Material.TranslucencyPass == MTP_BeforeDOF;
	const uint32 Flags = BlendInputs | (bBefore ? OpacityBeforeDOF : 0) | (bSampleAlpha ? OpacitySample : 0);
	for (const auto Mode : {ESurfaceBlend::Masked, ESurfaceBlend::Translucent})
	{
		const auto* Target = TextureSurface(SurfacePermutation(Recipe, Mode, Recipe.bTwoSided, Flags));
		if (!Target || !SupportsUsage(Material, *Target))
		{
			return 0;
		}
	}
	return Flags;
}

bool TextureSettings(const UMaterial& Material, FTextureSurface& Requested)
{
	Requested.bUI = Material.MaterialDomain == MD_UI;
	Requested.bTwoSided = Material.IsTwoSided();
	Requested.bLit = Material.GetShadingModels().GetShadingModelField() == (1u << MSM_DefaultLit);
	if ((!Requested.bUI && Material.MaterialDomain != MD_Surface) ||
	    (!Requested.bLit && Material.GetShadingModels().GetShadingModelField() != (1u << MSM_Unlit)) ||
	    (Material.GetBlendMode() != Material.BlendMode &&
	     !(Material.BlendMode == BLEND_Masked && Material.GetBlendMode() == BLEND_Opaque)) ||
	    !Material.IsEditorOnlyDataValid() || Material.IsShadingModelFromMaterialExpression() ||
	    Material.bUseMaterialAttributes || Material.bEnableExecWire || Material.bUsedAsSpecialEngineMaterial ||
	    Material.bIsSky || Material.Wireframe || Material.bFullyRough || Material.bEnableTessellation ||
	    Material.bIsThinSurface || Material.DitheredLODTransition || Material.DitherOpacityMask ||
	    Material.bHasPixelAnimation || Material.bDisableDepthTest || Material.bCastDynamicShadowAsMasked ||
	    Material.bEnableDisplacementFade || Material.NumCustomizedUVs || Material.bWriteOnlyAlpha ||
	    Material.bUsesDistortion || !Material.GetReferencedTextureCollections().IsEmpty())
	{
		return false;
	}
	const auto& Inputs = *Material.GetEditorOnlyData();
	Requested.bNormal = Requested.bLit && Inputs.Normal.Expression;
	Requested.bORM = Requested.bLit && Inputs.Metallic.Expression && Inputs.AmbientOcclusion.Expression;
	const UMaterial& Defaults = *GetDefault<UMaterial>();
	bool bTransparent = false;
	switch (Material.BlendMode)
	{
	case BLEND_Opaque:
		// A descendant may turn masking back on. Keep the complete input
		// and its texture ordinals even when the base bypasses the mask.
		Requested.Blend = Inputs.OpacityMask.Expression || Inputs.OpacityMask.UseConstant ||
		                          Material.OpacityMaskClipValue != DefaultMaskClip || Material.bUseAlphaToCoverage
		                      ? ESurfaceBlend::Masked
		                      : ESurfaceBlend::Opaque;
		break;
	case BLEND_Masked:
		Requested.Blend = ESurfaceBlend::Masked;
		break;
	case BLEND_Translucent:
	case BLEND_Additive:
		bTransparent = true;
		Requested.Blend = Material.BlendMode == BLEND_Additive ? ESurfaceBlend::Additive : ESurfaceBlend::Translucent;
		if (!Requested.bUI)
		{
			if (!SupportsTranslucency(Material))
			{
				return false;
			}
			Requested.bBeforeDOF = Material.TranslucencyPass == MTP_BeforeDOF;
		}
		break;
	default:
		return false;
	}
	return CompatibleSettings(Material, Defaults, true) &&
	       OnlySurfaceInputs(Inputs, !Requested.bLit, true,
	                         Requested.Blend == ESurfaceBlend::Masked || (bTransparent && !Requested.bLit),
	                         Requested.bNormal, Requested.bORM,
	                         Inputs.WorldPositionOffset.Expression && !Inputs.WorldPositionOffset.UseConstant,
	                         !Requested.bUI);
}

bool ParticleColor(const UMaterialExpression& Expression)
{
	// ParticleColor does not export StaticClass in the installed editor.
	return Expression.GetClass()->GetPathName() == TEXT("/Script/Engine.MaterialExpressionParticleColor");
}

enum class EPin
{
	Operand,
	Color,
	Roughness
};

class FCompiler
{
public:
	bool Compile(const UMaterial& Material, FProgram& Out, bool bLibrary = false)
	{
		if (!Graph.Initialize(Material))
		{
			return false;
		}

		const bool bAdditive = Out.Kind == EKind::AdditiveTexture;
		const bool bCompiled = bLibrary    ? CompileTextureSurface(Material, Out)
		                       : bAdditive ? CompileAdditive(Material, Out)
		                                   : CompileOpaque(*Material.GetEditorOnlyData(), Out);
		// An unvisited expression may be a custom shader output.
		if (!bCompiled || !Graph.Complete())
		{
			return false;
		}
		for (const UMaterialExpression* Expression : Graph.Root.Members)
		{
			if (!Graph.Root.Indices.Contains(Expression) && !ParameterIndices.Contains(Expression) &&
			    !Consumed.Contains(Expression))
			{
				return false;
			}
		}
		Out.Nodes = MoveTemp(Nodes);
		return CaptureNumericInputs(Material.GetCachedExpressionData(), Out);
	}

	// UE inventories every referenced texture, including defaults hidden
	// by function arguments. Preserve the order of live textures and emit
	// the exact same indices in the shader program and object cache.
	bool BindTextures(const UMaterial& Material, FProgram& Program, FCompiledMaterial& Compiled) const
	{
		const auto References = Material.GetReferencedTextures();
		if (Program.Kind == EKind::SolidColor)
		{
			return References.IsEmpty();
		}

		static_assert(MaxTextureBindings <= MAX_uint16 && MaxTextureBindings <= FSurfaceLayout::Limit);
		for (const auto& Route : Program.Routes)
		{
			// Reserve one of the role's slots for the default binding.
			if (Route.Extras.Num() >= FTextureChoice::Count)
			{
				return false;
			}
		}
		int32 Ordinals[MaxTextureBindings];
		int32 Num = 0;
		// Visit the same fields before and after compaction. Their order is
		// independent from the order of UE's global parameter set.
		auto Visit = [&](auto&& Process)
		{
			Process(Program.TextureIndex);
			if (Program.Normal.Index != INDEX_NONE)
			{
				Process(Program.Normal.Index);
			}
			if (Program.ORM.Index != INDEX_NONE)
			{
				Process(Program.ORM.Index);
			}
			if (Program.Coverage.Index != INDEX_NONE)
			{
				Process(Program.Coverage.Index);
			}
			if (Program.Emission.Index != INDEX_NONE)
			{
				Process(Program.Emission.Index);
			}
			for (auto& Route : Program.Routes)
			{
				for (auto& Binding : Route.Extras)
				{
					Process(Binding.Index);
				}
			}
		};
		Visit([&](int32 Index) { Ordinals[Num++] = Index; });
		FSurfaceLayout Layout;
		if (!Layout.Resolve(References.Num(), Ordinals, Num))
		{
			return false;
		}
		if (References.Num() == Layout.Count)
		{
			return true;
		}
		int32 Next = 0;
		for (int32 I = 0; I < References.Num(); ++I)
		{
			if (Next < Layout.Count && Layout.Source[Next] == I)
			{
				++Next;
			}
			else if (!Overridden.Contains(References[I].Get()))
			{
				return false;
			}
		}
		int32 Position = 0;
		Visit([&](int32& Index) { Index = Ordinals[Position++]; });
		Compiled.Layout = Layout;
		return true;
	}

private:
	// Follow only links in the current graph. A named use may share a
	// declaration with other uses, but cycles must not consume the stack.
	const FExpressionInput* Trace(const FExpressionInput& Input)
	{
		const FExpressionInput* Pin = &Input;
		for (int32 I = 0; I < MaxNodes; ++I)
		{
			const UMaterialExpression* Node = Pin->Expression;
			if (!Graph.Current->Members.Contains(Node))
			{
				return nullptr;
			}
			const auto* Wire = Exact<UMaterialExpressionReroute>(Node);
			const auto* Use = Exact<UMaterialExpressionNamedRerouteUsage>(Node);
			const auto* Declaration = Exact<UMaterialExpressionNamedRerouteDeclaration>(Node);
			if (!Wire && !Use && !Declaration)
			{
				return Pin;
			}
			if (Pin->OutputIndex != 0 || Pin->Mask)
			{
				return nullptr;
			}
			Consumed.Add(Node);
			if (Use)
			{
				Declaration = Use->Declaration.Get();
				if (!Graph.Current->Members.Contains(Declaration) || !Use->DeclarationGuid.IsValid() ||
				    Use->DeclarationGuid != Declaration->VariableGuid)
				{
					return nullptr;
				}
				Consumed.Add(Declaration);
			}
			Pin = Wire ? &Wire->Input : &Declaration->Input;
		}
		return nullptr;
	}

	// Keep each invocation's expression memoization separate. Calls can
	// also return more than one output, so follow the actual output pin
	// before memoizing the expression at the end of the link.
	const FExpressionInput* Resolve(const FExpressionInput& Input)
	{
		const FExpressionInput* Pin = Trace(Input);
		for (int32 I = 0; Pin && I < MaxNodes; ++I)
		{
			const auto* Call = Exact<UMaterialExpressionMaterialFunctionCall>(Pin->Expression);
			if (!Call)
			{
				return Pin;
			}
			Consumed.Add(Call);
			const FExpressionInput* Output = Graph.Enter(*Call, *Pin);
			Pin = Output ? Trace(*Output) : nullptr;
		}
		return nullptr;
	}

	// FunctionInput uses UE's ValidCast. A scalar can be broadcast,
	// a wider vector can be truncated, and short vectors cannot be padded.
	int32 ConvertInput(int32 Index, EFunctionInputType Type)
	{
		if (!Widths.IsValidIndex(Index) || Type > FunctionInput_Vector4)
		{
			return INDEX_NONE;
		}
		const int32 From = Widths[Index];
		const int32 To = int32(Type) + 1;
		if (From == To)
		{
			return Index;
		}
		if (From > To)
		{
			return Channels(Index, (1u << To) - 1u);
		}
		if (From != 1)
		{
			return INDEX_NONE;
		}
		const int32 Pair = Binary(EOperation::Append, Index, Index);
		return To == 2 ? Pair : Binary(EOperation::Append, Pair, To == 3 ? Index : Pair);
	}

	int32 DefaultInput(const UMaterialExpressionFunctionInput& Input)
	{
		const auto& Value = Input.PreviewValue;
		switch (Input.InputType)
		{
		case FunctionInput_Scalar:
			return Scalar(Value.X);
		case FunctionInput_Vector2:
		{
			const int32 X = Scalar(Value.X);
			return Binary(EOperation::Append, X, Scalar(Value.Y));
		}
		case FunctionInput_Vector3:
			return Literal(EOperation::RGB, FLinearColor(Value.X, Value.Y, Value.Z));
		case FunctionInput_Vector4:
			return Literal(EOperation::RGBA, FLinearColor(Value.X, Value.Y, Value.Z, Value.W));
		default:
			return INDEX_NONE;
		}
	}

	int32 NumericArgument(const UMaterialExpressionFunctionInput& Input)
	{
		TGuardValue<FInvocation*> Scope(Graph.Current, Graph.Current);
		const FExpressionInput* Pin = Graph.Bind(Input);
		if (!Pin || Input.InputType > FunctionInput_Vector4)
		{
			return INDEX_NONE;
		}
		return Pin->Expression ? ConvertInput(ExpressionIndex(*Pin, EPin::Operand), Input.InputType)
		                       : DefaultInput(Input);
	}

	enum class EChannel
	{
		Color,
		Alpha,
		Mask,
		Normal,
		Occlusion,
		Roughness,
		Metallic
	};

	struct FFactors
	{
		// During compilation these indices refer to the shared sample
		// inventory. Zero means no texture in any branch.
		FTextureChoice Samples;
		bool bParticle = false;
		int32 Uniform = INDEX_NONE;
		// For a mask, Uniform holds the additive offset and the default
		// weights select the original alpha of the untinted sample.
		int32 Weights = INDEX_NONE;
		int32 Second = INDEX_NONE;
		int32 Mix = INDEX_NONE;
		int32 TargetOffset = INDEX_NONE;
		int32 Gain = INDEX_NONE;
		FUVRoots UV;

		bool Sampled() const
		{
			return Samples.Slots[0] != 0;
		}

		bool SameSample(const FFactors& Other) const
		{
			return Samples == Other.Samples && UV == Other.UV;
		}

		bool PureSample() const
		{
			return Sampled() && !bParticle && Uniform == INDEX_NONE;
		}
	};

	// Follow identity inputs only. A UV, texture or named channel must
	// arrive unchanged at the sample that the installed shader will use.
	const FExpressionInput* Forward(const FExpressionInput& Input, EFunctionInputType Expected)
	{
		const auto* Pin = &Input;
		for (int32 I = 0; I < MaxNodes; ++I)
		{
			Pin = Resolve(*Pin);
			const auto* Param = Pin ? Exact<UMaterialExpressionFunctionInput>(Pin->Expression) : nullptr;
			if (!Param)
			{
				return Pin;
			}
			if (!FullOutput(*Pin) || Param->InputType != Expected)
			{
				return nullptr;
			}
			const FExpressionInput* Preview = &Param->Preview;
			FInvocation* Definition = Graph.Current;
			Pin = Graph.Bind(*Param);
			if (Pin && Pin != Preview && Expected == FunctionInput_Texture2D && Preview->Expression)
			{
				// The preview is a node in the function, while the actual
				// texture pin now belongs to its caller.
				TGuardValue<FInvocation*> Scope(Graph.Current, Definition);
				const auto* Default = Trace(*Preview);
				const auto* Fallback = Default ? Exact<UMaterialExpressionTextureObject>(Default->Expression) : nullptr;
				if (Fallback && FullOutput(*Default))
				{
					Overridden.Add(Fallback->Texture.Get());
				}
			}
			if (!Pin || !Pin->Expression)
			{
				return nullptr;
			}
		}
		return nullptr;
	}

	static int32 TextureOrdinal(const UMaterial& Material, const UTexture* Texture)
	{
		int32 Ordinal = 0;
		for (const auto& Entry : Material.GetReferencedTextures())
		{
			if (Entry.Get() == Texture)
			{
				return Ordinal;
			}
			++Ordinal;
		}
		return INDEX_NONE;
	}

	static const UMaterialExpression* TextureParameter(const UMaterialExpressionTextureBase* Source)
	{
		return Exact<UMaterialExpressionTextureObjectParameter>(Source) ||
		               Exact<UMaterialExpressionTextureSampleParameter2D>(Source)
		           ? Source
		           : nullptr;
	}

	// The portable program uses a fixed order for feature levels and
	// UE's native order for quality levels. Missing overrides inherit pin 0.
	struct FSwitchInputs
	{
		EOperation Op = EOperation::Feature;
		const FExpressionInput* Pins[5] = {};

		ESwitchAxis Axis() const
		{
			return Op == EOperation::Feature       ? ESwitchAxis::Feature
			       : Op == EOperation::Quality     ? ESwitchAxis::Quality
			       : Op == EOperation::ShadingPath ? ESwitchAxis::Path
			                                       : ESwitchAxis::VirtualTexture;
		}

		bool Read(const UMaterialExpression* Expression)
		{
			if (const auto* Feature = Exact<UMaterialExpressionFeatureLevelSwitch>(Expression))
			{
				for (int32 I = 0; I < ERHIFeatureLevel::Num; ++I)
				{
					if (I != ERHIFeatureLevel::ES3_1 && I != ERHIFeatureLevel::SM5 && I != ERHIFeatureLevel::SM6 &&
					    Feature->Inputs[I].Expression)
					{
						return false;
					}
				}
				Op = EOperation::Feature;
				Pins[0] = &Feature->Default;
				Pins[1] = &Feature->Inputs[ERHIFeatureLevel::ES3_1];
				Pins[2] = &Feature->Inputs[ERHIFeatureLevel::SM5];
				Pins[3] = &Feature->Inputs[ERHIFeatureLevel::SM6];
			}
			else if (const auto* Path = Exact<UMaterialExpressionShadingPathSwitch>(Expression))
			{
				static_assert(ERHIShadingPath::Num == 3);
				Op = EOperation::ShadingPath;
				Pins[0] = &Path->Default;
				Pins[1] = &Path->Inputs[ERHIShadingPath::Mobile];
				Pins[2] = &Path->Inputs[ERHIShadingPath::Deferred];
				Pins[3] = &Path->Inputs[ERHIShadingPath::Forward];
			}
			// Installed Engine builds do not export this class's StaticClass.
			else if (Expression && Expression->GetClass()->GetPathName() ==
			                           TEXT("/Script/Engine.MaterialExpressionVirtualTextureFeatureSwitch"))
			{
				const auto* Switch = static_cast<const UMaterialExpressionVirtualTextureFeatureSwitch*>(Expression);
				Op = EOperation::VirtualTexture;
				Pins[0] = &Switch->No;
				Pins[1] = &Switch->Yes;
				return Switch->No.Expression && Switch->Yes.Expression;
			}
			else if (const auto* Quality = Exact<UMaterialExpressionQualitySwitch>(Expression))
			{
				static_assert(EMaterialQualityLevel::Num == 4);
				Op = EOperation::Quality;
				Pins[0] = &Quality->Default;
				for (int32 I = 0; I < EMaterialQualityLevel::Num; ++I)
				{
					Pins[I + 1] = &Quality->Inputs[I];
				}
			}
			else
			{
				return false;
			}
			return Pins[0]->Expression != nullptr;
		}
	};

	// Each UV set contributes two pairs of coefficients, one for
	// native coordinates and one for the result of Un Mirror.
	struct FCoordinates
	{
		static constexpr int32 TermCount = 2 * MaxUVChannels;
		TStaticArray<int32, TermCount> Weights{InPlace, INDEX_NONE};
		int32 Offset = INDEX_NONE;
		struct FPan
		{
			int32 Speed = INDEX_NONE;
			int32 Controls = INDEX_NONE;
			int32 Gain = INDEX_NONE;
			int32 Period = INDEX_NONE;
		};
		TStaticArray<FPan, MaxUVPans> Pans{};
		int32 PanCount = 0;

		bool HasWeights(int32 First = 0) const
		{
			for (int32 I = First; I < TermCount; ++I)
			{
				if (Weights[I] != INDEX_NONE)
				{
					return true;
				}
			}
			return false;
		}
	};

	bool BaseUV(int32 Channel, bool bUnMirrorU, bool bUnMirrorV, float U, float V, FCoordinates& Out)
	{
		if (Channel < 0 || Channel >= MaxUVChannels || !FMath::IsFinite(U) || !FMath::IsFinite(V))
		{
			return false;
		}
		// Apply UE's single-scalar and identity cases before separating axes.
		if (FMath::Abs(U - V) <= UE_SMALL_NUMBER)
		{
			U = V = FMath::Abs(U - 1.f) > UE_SMALL_NUMBER ? U : 1.f;
		}
		auto Weight = [&](float X, float Y)
		{
			const int32 A = Scalar(X);
			return X == Y ? A : Binary(EOperation::Append, A, Scalar(Y));
		};
		for (int32 Mirror = 0; Mirror < 2; ++Mirror)
		{
			const bool bU = bUnMirrorU == bool(Mirror);
			const bool bV = bUnMirrorV == bool(Mirror);
			if (bU || bV)
			{
				int32& Term = Out.Weights[2 * Channel + Mirror];
				Term = Weight(bU ? U : 0.f, bV ? V : 0.f);
				if (Term == INDEX_NONE)
				{
					return false;
				}
			}
		}
		return true;
	}

	int32 PeriodPair(int32 Input)
	{
		if (Input != INDEX_NONE)
		{
			return Input;
		}
		const int32 Unit = Scalar(1.f);
		return Binary(EOperation::Append, Unit, Scalar(0.f));
	}

	int32 UVPair(int32 Input, float Default = 0.f)
	{
		if (Input == INDEX_NONE)
		{
			Input = Scalar(Default);
		}
		if (!Widths.IsValidIndex(Input))
		{
			return INDEX_NONE;
		}
		return Widths[Input] == 2 ? Input : Widths[Input] == 1 ? Binary(EOperation::Append, Input, Input) : INDEX_NONE;
	}

	int32 UVSum(EOperation Op, int32 Left, int32 Right)
	{
		if (Right == INDEX_NONE)
		{
			return Left;
		}
		if (Left == INDEX_NONE && Op == EOperation::Add)
		{
			return Right;
		}
		return Binary(Op, Left == INDEX_NONE ? Scalar(0.f) : Left, Right);
	}

	bool CombineUV(EOperation Op, FCoordinates Left, FCoordinates Right, FCoordinates& Out)
	{
		if (Op == EOperation::Add || Op == EOperation::Subtract)
		{
			if (Left.PanCount + Right.PanCount > MaxUVPans)
			{
				return false;
			}
			Out = Left;
			for (int32 I = 0; I < Right.PanCount; ++I)
			{
				auto& Pan = Out.Pans[Out.PanCount++];
				Pan = Right.Pans[I];
				// Negate the result of each wrapped pan, never its speed.
				if (Op == EOperation::Subtract)
				{
					Pan.Gain = Pan.Gain == INDEX_NONE ? Scalar(-1.f) : Binary(Op, Scalar(0.f), Pan.Gain);
					if (Pan.Gain == INDEX_NONE)
					{
						return false;
					}
				}
			}
			for (int32 I = 0; I < FCoordinates::TermCount; ++I)
			{
				Out.Weights[I] = UVSum(Op, Left.Weights[I], Right.Weights[I]);
				if (Out.Weights[I] == INDEX_NONE && (Left.Weights[I] != INDEX_NONE || Right.Weights[I] != INDEX_NONE))
				{
					return false;
				}
			}
			Out.Offset = UVSum(Op, Left.Offset, Right.Offset);
			return Out.Offset != INDEX_NONE || (Left.Offset == INDEX_NONE && Right.Offset == INDEX_NONE);
		}
		if (Op == EOperation::Multiply && !Left.HasWeights() && !Left.PanCount)
		{
			Swap(Left, Right);
		}
		// Reject products of two varying inputs and division by varying coordinates.
		if (Right.HasWeights() || Right.PanCount || Right.Offset == INDEX_NONE)
		{
			return false;
		}
		Out = Left;
		for (int32& Weight : Out.Weights)
		{
			if (Weight != INDEX_NONE)
			{
				Weight = Binary(Op, Weight, Right.Offset);
				if (Weight == INDEX_NONE)
				{
					return false;
				}
			}
		}
		Out.Offset = Binary(Op, Left.Offset, Right.Offset);
		for (int32 I = 0; I < Out.PanCount; ++I)
		{
			auto& Gain = Out.Pans[I].Gain;
			Gain = Op == EOperation::Multiply && Gain == INDEX_NONE
			           ? Right.Offset
			           : Binary(Op, Gain == INDEX_NONE ? Scalar(1.f) : Gain, Right.Offset);
			if (Gain == INDEX_NONE)
			{
				return false;
			}
		}
		return Left.Offset == INDEX_NONE || Out.Offset != INDEX_NONE;
	}

	template <typename T> bool UVMath(const T& Expression, EOperation Op, int32 Level, FCoordinates& Out)
	{
		FCoordinates A, B;
		return ReadUV(Expression.A, Expression.ConstA, Level + 1, A) &&
		       ReadUV(Expression.B, Expression.ConstB, Level + 1, B) && CombineUV(Op, A, B, Out);
	}

	bool BlendUV(const UMaterialExpressionLinearInterpolate& Blend, int32 Level, FCoordinates& Out)
	{
		FCoordinates A, B, Alpha;
		if (!ReadUV(Blend.A, Blend.ConstA, Level + 1, A) || !ReadUV(Blend.B, Blend.ConstB, Level + 1, B) ||
		    !ReadUV(Blend.Alpha, Blend.ConstAlpha, Level + 1, Alpha) || Alpha.HasWeights() || Alpha.PanCount ||
		    Alpha.Offset == INDEX_NONE)
		{
			return false;
		}
		// A uniform alpha can weight both coordinates independently.
		// Avoid clamping so authored extrapolation also survives.
		FCoordinates Inverse, Left, Right;
		Inverse.Offset = Binary(EOperation::Subtract, Scalar(1.f), Alpha.Offset);
		return Inverse.Offset != INDEX_NONE && CombineUV(EOperation::Multiply, A, Inverse, Left) &&
		       CombineUV(EOperation::Multiply, B, Alpha, Right) && CombineUV(EOperation::Add, Left, Right, Out);
	}

	// A shared coordinate branch can feed both sides of an affine sum
	// or several texture channels. Give equivalent selections one root.
	int32 SharedUVSwitch(const FNode& Selection)
	{
		for (const int32 Input : Selection.Inputs)
		{
			if (Input != INDEX_NONE && Input != Selection.Inputs[0])
			{
				const int32 Root = Nodes.IndexOfByPredicate(
				    [&Selection](const FNode& Node) {
					    return Node.Op == Selection.Op &&
					           !FMemory::Memcmp(Node.Inputs, Selection.Inputs, sizeof(Selection.Inputs));
				    });
				return Root == INDEX_NONE ? Append(Selection) : Root;
			}
		}
		// All connected pins have the same value. Unconnected pins
		// already inherit the first pin.
		return Selection.Inputs[0];
	}

	bool UVSwitch(const FSwitchInputs& Switch, int32 Level, FCoordinates& Out)
	{
		FCoordinates Branches[5];
		for (int32 I = 0; I < UE_ARRAY_COUNT(Switch.Pins); ++I)
		{
			const auto* Pin = Switch.Pins[I];
			if (Pin && Pin->Expression)
			{
				if (!ReadUV(*Pin, 0.f, Level + 1, Branches[I]))
				{
					return false;
				}
				Out.PanCount = FMath::Max(Out.PanCount, Branches[I].PanCount);
			}
		}

		// Missing terms are zero, except gain and the inactive period
		// divisor. A missing switch pin inherits the default instead.
		enum class EDefault : uint8
		{
			Zero,
			Unit,
			InactivePeriod
		};
		auto Select = [&](int32& Root, auto Read, EDefault Default)
		{
			bool bUsed = false;
			for (const auto& Branch : Branches)
			{
				bUsed |= Read(Branch) != INDEX_NONE;
			}
			if (!bUsed)
			{
				return true;
			}
			FNode Node;
			Node.Op = Switch.Op;
			int32 Fallback = INDEX_NONE;
			for (int32 I = 0; I < UE_ARRAY_COUNT(Switch.Pins); ++I)
			{
				if (!Switch.Pins[I] || !Switch.Pins[I]->Expression)
				{
					continue;
				}
				const int32 Value = Read(Branches[I]);
				if (Value == INDEX_NONE && Fallback == INDEX_NONE)
				{
					Fallback = Default == EDefault::InactivePeriod
					               ? PeriodPair(INDEX_NONE)
					               : UVPair(INDEX_NONE, Default == EDefault::Unit ? 1.f : 0.f);
				}
				Node.Inputs[I] = Value == INDEX_NONE ? Fallback : UVPair(Value);
				if (Node.Inputs[I] == INDEX_NONE)
				{
					return false;
				}
			}
			Root = SharedUVSwitch(Node);
			return Root != INDEX_NONE;
		};

		for (int32 I = 0; I < FCoordinates::TermCount; ++I)
		{
			if (!Select(Out.Weights[I], [I](const FCoordinates& Value) { return Value.Weights[I]; }, EDefault::Zero))
			{
				return false;
			}
		}
		for (int32 I = 0; I < Out.PanCount; ++I)
		{
			auto& Pan = Out.Pans[I];
			if (!Select(
			        Pan.Speed, [I](const FCoordinates& Value) { return Value.Pans[I].Speed; }, EDefault::Zero) ||
			    !Select(
			        Pan.Controls, [I](const FCoordinates& Value) { return Value.Pans[I].Controls; }, EDefault::Zero) ||
			    !Select(
			        Pan.Gain, [I](const FCoordinates& Value) { return Value.Pans[I].Gain; }, EDefault::Unit) ||
			    !Select(
			        Pan.Period, [I](const FCoordinates& Value) { return Value.Pans[I].Period; },
			        EDefault::InactivePeriod))
			{
				return false;
			}
		}
		return Select(Out.Offset, [](const FCoordinates& Value) { return Value.Offset; }, EDefault::Zero);
	}

	bool PanUV(const UMaterialExpressionPanner& Pan, int32 Level, FCoordinates& Out)
	{
		const UMaterialExpressionTime* Clock = nullptr;
		if (Pan.Time.Expression)
		{
			TGuardValue<FInvocation*> Scope(Graph.Current, Graph.Current);
			const auto* Source = Forward(Pan.Time, FunctionInput_Scalar);
			if (Source && FullOutput(*Source))
			{
				Clock = Exact<UMaterialExpressionTime>(Source->Expression);
			}
			if (Clock)
			{
				if (Clock->bOverride_Period &&
				    (!FMath::IsFinite(Clock->Period) || (Clock->Period != 0.f && FMath::Abs(Clock->Period) < FLT_MIN)))
				{
					return false;
				}
				Consumed.Add(Clock);
			}
		}
		const bool bFrameTime = !Pan.Time.Expression || (Clock && (!Clock->bOverride_Period || Clock->Period != 0.f));
		const int32 Time = bFrameTime ? INDEX_NONE : Clock ? Scalar(0.f) : ExpressionIndex(Pan.Time, EPin::Operand);
		int32 Speed;
		if (Pan.Speed.Expression)
		{
			const int32 Input = ExpressionIndex(Pan.Speed, EPin::Operand);
			Speed = Widths.IsValidIndex(Input) && Widths[Input] >= 2 ? Channels(Input, 3) : INDEX_NONE;
		}
		else
		{
			const int32 X = Scalar(Pan.SpeedX);
			Speed = Binary(EOperation::Append, X, Scalar(Pan.SpeedY));
		}
		if (Speed == INDEX_NONE)
		{
			return false;
		}
		FCoordinates Base;
		if (Pan.Coordinate.Expression)
		{
			if (!ReadUV(Pan.Coordinate, 0.f, Level + 1, Base))
			{
				return false;
			}
		}
		else if (!BaseUV(Pan.ConstCoordinate, false, false, 1.f, 1.f, Base))
		{
			return false;
		}
		if (bFrameTime)
		{
			if (Base.PanCount >= MaxUVPans)
			{
				return false;
			}
			Out = Base;
			auto& Motion = Out.Pans[Out.PanCount++];
			Motion.Speed = Speed;
			if (Clock && Clock->bOverride_Period)
			{
				const int32 Seconds = Scalar(FMath::Abs(Clock->Period));
				Motion.Period = Binary(EOperation::Append, Seconds, Scalar(1.f));
				if (Motion.Period == INDEX_NONE)
				{
					return false;
				}
			}
			const int32 ClockType = Scalar(Clock && Clock->bIgnorePause ? 1.f : 0.f);
			Motion.Controls = Binary(EOperation::Append, ClockType, Scalar(Pan.bFractionalPart ? 1.f : 0.f));
			return Motion.Controls != INDEX_NONE;
		}
		if (!Widths.IsValidIndex(Time) || Widths[Time] != 1)
		{
			return false;
		}
		const int32 Delta = Unary(Pan.bFractionalPart ? EOperation::Frac : EOperation::Periodic,
		                          Binary(EOperation::Multiply, Time, Speed));
		FCoordinates Uniform;
		Uniform.Offset = Delta;
		return Delta != INDEX_NONE && CombineUV(EOperation::Add, Base, Uniform, Out);
	}

	bool ReadUV(const FExpressionInput& Input, float Default, int32 Level, FCoordinates& Out)
	{
		if (Level >= 64 || --FactorBudget < 0)
		{
			return false;
		}
		if (!Input.Expression)
		{
			Out.Offset = Scalar(Default);
			return Out.Offset != INDEX_NONE;
		}
		TGuardValue<FInvocation*> Scope(Graph.Current, Graph.Current);
		const auto* Pin = Resolve(Input);
		if (!Pin || !Graph.Current->Members.Contains(Pin->Expression))
		{
			return false;
		}
		const UMaterialExpression* Expression = Pin->Expression;
		if (const auto* UV = Exact<UMaterialExpressionTextureCoordinate>(Expression))
		{
			if (Pin->OutputIndex || (Pin->Mask && (!Pin->MaskR || !Pin->MaskG || Pin->MaskB || Pin->MaskA)))
			{
				return false;
			}
			Consumed.Add(UV);
			return BaseUV(UV->CoordinateIndex, UV->UnMirrorU, UV->UnMirrorV, UV->UTiling, UV->VTiling, Out);
		}
		if (FullOutput(*Pin))
		{
			Consumed.Add(Expression);
			if (const auto* Formal = Exact<UMaterialExpressionFunctionInput>(Expression);
			    Formal && Formal->InputType == FunctionInput_Vector2)
			{
				const auto* Argument = Graph.Bind(*Formal);
				if (!Argument)
				{
					return false;
				}
				if (Argument->Expression)
				{
					return ReadUV(*Argument, 0.f, Level + 1, Out);
				}
				Out.Offset = DefaultInput(*Formal);
				return Out.Offset != INDEX_NONE;
			}
			if (const auto* Add = Exact<UMaterialExpressionAdd>(Expression))
			{
				return UVMath(*Add, EOperation::Add, Level, Out);
			}
			if (const auto* Sub = Exact<UMaterialExpressionSubtract>(Expression))
			{
				return UVMath(*Sub, EOperation::Subtract, Level, Out);
			}
			if (const auto* Mul = Exact<UMaterialExpressionMultiply>(Expression))
			{
				return UVMath(*Mul, EOperation::Multiply, Level, Out);
			}
			if (const auto* Div = Exact<UMaterialExpressionDivide>(Expression))
			{
				return UVMath(*Div, EOperation::Divide, Level, Out);
			}
			if (const auto* Blend = Exact<UMaterialExpressionLinearInterpolate>(Expression))
			{
				return BlendUV(*Blend, Level, Out);
			}
			if (const auto* Pan = Exact<UMaterialExpressionPanner>(Expression))
			{
				return PanUV(*Pan, Level, Out);
			}
			FSwitchInputs Switch;
			if (Switch.Read(Expression))
			{
				return UVSwitch(Switch, Level, Out);
			}
		}
		Out.Offset = ExpressionIndex(*Pin, EPin::Operand);
		return Widths.IsValidIndex(Out.Offset) && (Widths[Out.Offset] == 1 || Widths[Out.Offset] == 2);
	}

	bool SampleUV(const UMaterialExpressionTextureSample& Sample, FUVRoots& Root)
	{
		if (!Sample.Coordinates.Expression && !Sample.ConstCoordinate)
		{
			return true;
		}
		if (const auto* Existing = Graph.Current->UVRoots.Find(&Sample))
		{
			Root = *Existing;
			return true;
		}
		FCoordinates Terms;
		if (Sample.Coordinates.Expression)
		{
			// Keep direct unit UV0 on the original sample path.
			TGuardValue<FInvocation*> Scope(Graph.Current, Graph.Current);
			const auto* Pin = Forward(Sample.Coordinates, FunctionInput_Vector2);
			const auto* UV = Pin ? Exact<UMaterialExpressionTextureCoordinate>(Pin->Expression) : nullptr;
			if (UV && !Pin->OutputIndex && !UV->CoordinateIndex && UV->UTiling == 1.f && UV->VTiling == 1.f &&
			    !UV->UnMirrorU && !UV->UnMirrorV &&
			    (!Pin->Mask || (Pin->MaskR && Pin->MaskG && !Pin->MaskB && !Pin->MaskA)))
			{
				Consumed.Add(UV);
				return true;
			}
		}
		const bool bValid = Sample.Coordinates.Expression
		                        ? ReadUV(Sample.Coordinates, 0.f, 0, Terms)
		                        : BaseUV(Sample.ConstCoordinate, false, false, 1.f, 1.f, Terms);
		if (!bValid)
		{
			return false;
		}
		// Plain UV0 needs only the existing scale and offset. When
		// other terms participate, explicitly clear the host's unit
		// UV0 weight even if the authored sum excludes that channel.
		const bool bWeighted = Terms.HasWeights(1);
		if (bWeighted)
		{
			for (int32 Channel = 0; Channel < MaxUVChannels; ++Channel)
			{
				const int32 Raw = Terms.Weights[2 * Channel];
				const int32 Fixed = Terms.Weights[2 * Channel + 1];
				if (Channel && Raw == INDEX_NONE && Fixed == INDEX_NONE)
				{
					continue;
				}
				const int32 XY = UVPair(Raw);
				Root.Weights[Channel] = Binary(EOperation::Append, XY, UVPair(Fixed));
				if (Root.Weights[Channel] == INDEX_NONE)
				{
					return false;
				}
			}
		}
		const int32 Scale = bWeighted ? UVPair(INDEX_NONE, 1.f) : UVPair(Terms.Weights[0]);
		const int32 Offset = UVPair(Terms.Offset);
		Root.Transform = Binary(EOperation::Append, Scale, Offset);
		for (int32 I = 0; I < Terms.PanCount; ++I)
		{
			const auto& Pan = Terms.Pans[I];
			Root.Motion[I] = Binary(EOperation::Append, Pan.Speed, Pan.Controls);
			if (Root.Motion[I] == INDEX_NONE)
			{
				return false;
			}
			if (Pan.Gain != INDEX_NONE || Pan.Period != INDEX_NONE)
			{
				const int32 Gain = UVPair(Pan.Gain, 1.f);
				Root.Settings[I] = Binary(EOperation::Append, Gain, PeriodPair(Pan.Period));
				if (Root.Settings[I] == INDEX_NONE)
				{
					return false;
				}
			}
		}
		Graph.Current->UVRoots.Add(&Sample, Root);
		return Root.Transform != INDEX_NONE;
	}

	// Intern reads by both their texture and their instance parameter.
	// Different names must remain independently overridable even when
	// their defaults point to the same physical asset.
	bool RegisterSample(const UMaterial& Material, const UMaterialExpressionTextureBase& Source, FTextureChoice& Out)
	{
		const int32 Index = TextureOrdinal(Material, Source.Texture.Get());
		if (Index == INDEX_NONE)
		{
			return false;
		}
		const auto* Parameter = TextureParameter(&Source);
		FString Name;
		if (Parameter &&
		    !CaptureParameter(Material.GetCachedExpressionData(), EMaterialParameterType::Texture, *Parameter, Name))
		{
			return false;
		}
		int32 Id = Samples.IndexOfByPredicate(
		    [&](const FTextureAlternative& Item)
		    { return Item.Index == Index && Item.Parameter == Name && !Item.Atlas.IsSet(); });
		if (Id == INDEX_NONE)
		{
			if (Samples.Num() >= MaxTextureBindings)
			{
				return false;
			}
			Id = Samples.AddDefaulted();
			auto& Item = Samples[Id];
			Item.bVirtual = Source.Texture->VirtualTextureStreaming != 0;
			Item.Index = Index;
			Item.Parameter = MoveTemp(Name);
			Item.Path = Source.Texture->GetPathName().ToLower();
		}
		const uint16 Binding = uint16(Id + 1);
		if (Source.SamplerType == SAMPLERTYPE_Masks || Source.SamplerType == SAMPLERTYPE_VirtualMasks)
		{
			MaskSamples.Add(Binding);
		}
		Out.Fill(Binding);
		return true;
	}

	// Canonicalize each role so repeated choices share a single binding.
	bool StoreRole(FProgram& Program, int32 Role, const FFactors& Selection)
	{
		FTextureRoute& Route = Program.Routes[Role];
		Route.Choice = Selection.Samples;
		Program.Transforms[Role] = Selection.UV.Transform;
		for (int32 Pan = 0; Pan < MaxUVPans; ++Pan)
		{
			Program.Transforms[PanMotionIndex(Pan, Role)] = Selection.UV.Motion[Pan];
			Program.Transforms[PanSettingsIndex(Pan, Role)] = Selection.UV.Settings[Pan];
		}
		for (int32 Channel = 0; Channel < MaxUVChannels; ++Channel)
		{
			Program.Transforms[UVWeightIndex(Channel, Role)] = Selection.UV.Weights[Channel];
		}
		uint16 Sources[FTextureChoice::Count];
		const int32 Count = Route.Choice.Localize(Samples.Num(), Sources);
		if (!Count)
		{
			return false;
		}
		const bool bVirtual = Samples[Sources[0] - 1].bVirtual;
		SamplerMask |= uint8(bVirtual) << Role;
		for (int32 I = 0; I < Count; ++I)
		{
			const FTextureAlternative& Input = Samples[Sources[I] - 1];
			if (Role && Input.Atlas.IsSet())
			{
				// Only the primary sample has the atlas row binding.
				return false;
			}
			if (I)
			{
				Route.Extras.Add(Input);
			}
			else if (Role == 0)
			{
				Program.Atlas = Input.Atlas;
				if (Input.Atlas.IsSet())
				{
					SamplerMask |= AtlasSampler;
				}
				Program.TexturePath = Input.Path;
				Program.TextureIndex = Input.Index;
				Program.TextureParameter = Input.Parameter;
			}
			else
			{
				(Role == 1              ? Program.Normal
				 : Role == CoverageRole ? Program.Coverage
				 : Role == EmissionRole ? Program.Emission
				                        : Program.ORM) = Input;
			}
			TextureParameters += int32(!Input.Parameter.IsEmpty());
		}
		return true;
	}

	bool TextureObject(const UMaterial& Material, const FExpressionInput& SamplePin, const FExpressionInput& Input,
	                   EMaterialSamplerType Type, FTextureChoice& Out, int32 Level)
	{
		if (Level >= 64 || --FactorBudget < 0)
		{
			return false;
		}
		TGuardValue<FInvocation*> Scope(Graph.Current, Graph.Current);
		const auto* Source = Forward(Input, FunctionInput_Texture2D);
		if (!Source || !FullOutput(*Source))
		{
			return false;
		}
		FSwitchInputs Switch;
		if (Switch.Read(Source->Expression))
		{
			Consumed.Add(Source->Expression);
			FTextureChoice Branches[5];
			const FTextureChoice* Choices[5]{};
			for (int32 I = 0; I < UE_ARRAY_COUNT(Switch.Pins); ++I)
			{
				if (Switch.Pins[I] && Switch.Pins[I]->Expression)
				{
					if (!TextureObject(Material, SamplePin, *Switch.Pins[I], Type, Branches[I], Level + 1))
					{
						return false;
					}
					Choices[I] = &Branches[I];
				}
			}
			Out.Combine(Switch.Axis(), Choices);
			return true;
		}
		const UMaterialExpressionTextureBase* Object = Exact<UMaterialExpressionTextureObject>(Source->Expression);
		if (!Object)
		{
			Object = Exact<UMaterialExpressionTextureObjectParameter>(Source->Expression);
		}
		if (!Object || !SampleTexture(Material, SamplePin, true, Type, Object))
		{
			return false;
		}
		Consumed.Add(Object);
		return RegisterSample(Material, *Object, Out);
	}

	// A row override is global to the material. A function called with
	// different time expressions still reads that same scalar parameter.
	int32 RegisterRow(const UMaterialExpressionCurveAtlasRowParameter& Node, int32 Row)
	{
		if (const auto* Existing = ParameterIndices.Find(&Node))
		{
			return *Existing;
		}
		const auto* Previous = Parameters.FindByPredicate(
		    [&Node](const UMaterialExpression* Other) { return Other->GetParameterName() == Node.GetParameterName(); });
		if (Previous)
		{
			const auto* Other = Exact<UMaterialExpressionCurveAtlasRowParameter>(*Previous);
			if (!Other || Other->Curve != Node.Curve || Other->Atlas != Node.Atlas)
			{
				return INDEX_NONE;
			}
			const int32 Shared = ParameterIndices.FindChecked(Other);
			ParameterIndices.Add(&Node, Shared);
			return Shared;
		}
		if (Parameters.Num() >= MaxNumericInputs)
		{
			return INDEX_NONE;
		}
		const int32 Input = Scalar(float(Row));
		Parameters.Add(&Node);
		ParameterIndices.Add(&Node, Input);
		return Input;
	}

	// RGB and alpha from the same call must select the same coordinates.
	bool ReadAtlas(const UMaterial& Material, const UMaterialExpressionCurveAtlasRowParameter& Node,
	               const FExpressionInput& Pin, EChannel Channel, FFactors& Out)
	{
		const bool bRGB = Channel == EChannel::Color && !Pin.OutputIndex &&
		                  (!Pin.Mask || (Pin.MaskR && Pin.MaskG && Pin.MaskB && !Pin.MaskA));
		const bool bAlpha = Channel == EChannel::Alpha && Pin.OutputIndex == 4 && Pin.Mask && !Pin.MaskR &&
		                    !Pin.MaskG && !Pin.MaskB && Pin.MaskA;
		if (!bRGB && !bAlpha)
		{
			return false;
		}
		if (const auto* Existing = Graph.Current->AtlasSamples.Find(&Node))
		{
			Out.Samples.Fill(*Existing);
			return true;
		}
		UCurveLinearColorAtlas* Atlas = Node.Atlas.Get();
		int32 Row;
		if (!IsValid(Atlas) || Atlas->GetClass() != UCurveLinearColorAtlas::StaticClass() || !Atlas->IsAsset() ||
		    !Atlas->HasAnyFlags(RF_Public) ||
		    Atlas->HasAnyFlags(RF_Transient | RF_ClassDefaultObject | RF_NeedLoad | RF_NeedPostLoad) ||
		    Atlas->GetOutermost()->HasAnyPackageFlags(PKG_EditorOnly | PKG_UncookedOnly | PKG_ContainsMap) ||
		    Atlas->VirtualTextureStreaming || Atlas->Availability != ETextureAvailability::GPU ||
		    Node.bUseCustomPrimitiveData || !IsValid(Node.Curve.Get()) ||
		    !Atlas->GetCurveIndex(Node.Curve.Get(), Row) || Row < 0 || uint32(Row) >= Atlas->TextureHeight)
		{
			return false;
		}
		const int32 Index = TextureOrdinal(Material, Atlas);
		if (Index == INDEX_NONE)
		{
			return false;
		}
		FAtlasInput Coordinates;
		Coordinates.Height = int32(Atlas->TextureHeight);
		Coordinates.Row = RegisterRow(Node, Row);
		if (Coordinates.Row == INDEX_NONE)
		{
			return false;
		}
		if (Node.InputTime.Expression)
		{
			Coordinates.Time = ExpressionIndex(Node.InputTime, EPin::Operand);
		}
		else
		{
			if (ZeroTime == INDEX_NONE)
			{
				ZeroTime = Scalar(0.f);
			}
			Coordinates.Time = ZeroTime;
		}
		if (!Widths.IsValidIndex(Coordinates.Time) || Widths[Coordinates.Time] != 1)
		{
			return false;
		}
		int32 Id = Samples.IndexOfByPredicate([&](const FTextureAlternative& Item)
		                                      { return Item.Index == Index && Item.Atlas == Coordinates; });
		if (Id == INDEX_NONE)
		{
			if (Samples.Num() >= MaxTextureBindings)
			{
				return false;
			}
			Id = Samples.Add(FTextureAlternative{{Atlas->GetPathName().ToLower(), {}, Index}, false, Coordinates});
		}
		Graph.Current->AtlasSamples.Add(&Node, uint16(Id + 1));
		Out.Samples.Fill(uint16(Id + 1));
		return true;
	}

	bool ReadSample(const UMaterial& Material, const FExpressionInput& Pin, EChannel Channel, FFactors& Out,
	                int32 Level)
	{
		const auto* Sample = static_cast<const UMaterialExpressionTextureSample*>(Pin.Expression);
		if (Channel == EChannel::Color || Channel == EChannel::Normal || Channel == EChannel::Mask)
		{
			if (!FullOutput(Pin))
			{
				return false;
			}
		}
		else
		{
			const int32 Component = Channel == EChannel::Occlusion   ? 1
			                        : Channel == EChannel::Roughness ? 2
			                        : Channel == EChannel::Metallic  ? 3
			                                                         : 4;
			if (Pin.OutputIndex != Component || Pin.Mask != 1 || Pin.MaskR != (Component == 1) ||
			    Pin.MaskG != (Component == 2) || Pin.MaskB != (Component == 3) || Pin.MaskA != (Component == 4))
			{
				return false;
			}
		}
		if (!SampleUV(*Sample, Out.UV))
		{
			return false;
		}
		const EMaterialSamplerType Type = Channel == EChannel::Mask     ? SAMPLERTYPE_MAX
		                                  : Channel == EChannel::Normal ? SAMPLERTYPE_Normal
		                                  : (Channel == EChannel::Color || Channel == EChannel::Alpha)
		                                      ? SAMPLERTYPE_Color
		                                      : SAMPLERTYPE_Masks;
		Consumed.Add(Sample);
		FExpressionInput RGB;
		RGB.Expression = Pin.Expression;
		if (Sample->TextureObject.Expression)
		{
			Overridden.Add(Sample->Texture.Get());
			return Exact<UMaterialExpressionTextureSample>(Sample) &&
			       TextureObject(Material, RGB, Sample->TextureObject, Type, Out.Samples, Level + 1);
		}
		return SampleTexture(Material, RGB, true, Type) && RegisterSample(Material, *Sample, Out.Samples);
	}

	bool LitMaps(const UMaterial& Material, const FTextureSurface& Recipe, FProgram& Out, FFactors& AO)
	{
		const auto& Data = *Material.GetEditorOnlyData();
		if (Recipe.bNormal)
		{
			FFactors Normal;
			if (Data.Normal.UseConstant || !FactorsFor(Material, Data.Normal, 1.0f, EChannel::Normal, Normal, 0) ||
			    !Normal.PureSample() || !StoreRole(Out, 1, Normal))
			{
				return false;
			}
		}
		if (Data.Roughness.Expression && Data.Roughness.UseConstant)
		{
			return false;
		}
		if (!Recipe.bORM)
		{
			Out.Opacity =
			    Operand(Data.Roughness, Data.Roughness.UseConstant
			                                ? Data.Roughness.Constant
			                                : FMaterialAttributeDefinitionMap::GetDefaultValue(MP_Roughness).X);
			return Out.Opacity != INDEX_NONE;
		}

		// All three inputs must agree on the packed texture for every
		// permutation. Only the green channel admits a numeric multiplier.
		FFactors Rough, Metal;
		if (Data.Metallic.UseConstant || Data.AmbientOcclusion.UseConstant ||
		    !FactorsFor(Material, Data.AmbientOcclusion, 1.0f, EChannel::Occlusion, AO, 0) ||
		    !FactorsFor(Material, Data.Roughness, 1.0f, EChannel::Roughness, Rough, 0) ||
		    !FactorsFor(Material, Data.Metallic, 1.0f, EChannel::Metallic, Metal, 0) || !AO.PureSample() ||
		    !Metal.PureSample() || Rough.bParticle || !AO.SameSample(Metal) || !AO.SameSample(Rough) ||
		    !StoreRole(Out, 2, AO))
		{
			return false;
		}
		Out.Opacity = Rough.Uniform == INDEX_NONE ? Scalar(1.0f) : Rough.Uniform;
		return Out.Opacity != INDEX_NONE;
	}

	bool SwitchFactors(const UMaterial& Material, const FSwitchInputs& Switch, EChannel Channel, FFactors& Out,
	                   int32 Level)
	{
		FFactors Branches[UE_ARRAY_COUNT(Switch.Pins)];
		const FTextureChoice* Choices[5]{};
		bool bHasUniform = false;
		const FFactors* Sample = nullptr;
		for (int32 I = 0; I < UE_ARRAY_COUNT(Switch.Pins); ++I)
		{
			const auto* Pin = Switch.Pins[I];
			if (!Pin || !Pin->Expression)
			{
				continue;
			}
			auto& Value = Branches[I];
			if (!FactorsFor(Material, *Pin, 1.f, Channel, Value, Level + 1) ||
			    (Channel != EChannel::Mask && Value.Sampled() != Branches[0].Sampled()) ||
			    Value.bParticle != Branches[0].bParticle)
			{
				return false;
			}
			Choices[I] = &Value.Samples;
			bHasUniform |= Value.Uniform != INDEX_NONE;
			if (Value.Sampled() && !Sample)
			{
				Sample = &Value;
			}
		}

		if (Channel == EChannel::Mask && Sample)
		{
			// A constant branch contributes no texels. Keep the sample
			// identity for the RGB match and switch its coefficients off.
			for (int32 I = 0; I < UE_ARRAY_COUNT(Switch.Pins); ++I)
			{
				auto& Branch = Branches[I];
				if (Choices[I] && !Branch.Sampled())
				{
					Branch.Weights = CoverageWeights(Branch);
					if (Branch.Weights == INDEX_NONE)
					{
						return false;
					}
					Branch.Samples = Sample->Samples;
					Branch.UV = Sample->UV;
				}
			}
		}
		Out = Branches[0];
		Out.Samples.Combine(Switch.Axis(), Choices);
		// Fill missing controls with the same values used by the cook.
		// In particular an unconnected sample uses raw UV0 with unit weight.
		auto Select = [&](int32 Index, auto Field)
		{
			bool bAny = false;
			for (int32 I = 0; I < UE_ARRAY_COUNT(Switch.Pins); ++I)
			{
				bAny |= Choices[I] && Field(Branches[I].UV) != INDEX_NONE;
			}
			if (!bAny)
			{
				return true;
			}
			FNode Selection;
			Selection.Op = Switch.Op;
			int32& Fallback = Field(UVDefaults);
			for (int32 I = 0; I < UE_ARRAY_COUNT(Switch.Pins); ++I)
			{
				if (!Choices[I])
				{
					continue;
				}
				const int32 Input = Field(Branches[I].UV);
				if (Input == INDEX_NONE && Fallback == INDEX_NONE)
				{
					Fallback = Literal(EOperation::RGBA, DefaultTransform(Index));
					if (Fallback == INDEX_NONE)
					{
						return false;
					}
				}
				Selection.Inputs[I] = Input == INDEX_NONE ? Fallback : Input;
			}
			int32& Root = Field(Out.UV);
			Root = SharedUVSwitch(Selection);
			return Root != INDEX_NONE;
		};
		if (!Select(0, [](FUVRoots& UV) -> int32& { return UV.Transform; }))
		{
			return false;
		}
		for (int32 Pan = 0; Pan < MaxUVPans; ++Pan)
		{
			if (!Select(PanMotionIndex(Pan, 0), [Pan](FUVRoots& UV) -> int32& { return UV.Motion[Pan]; }) ||
			    !Select(PanSettingsIndex(Pan, 0), [Pan](FUVRoots& UV) -> int32& { return UV.Settings[Pan]; }))
			{
				return false;
			}
		}
		for (int32 Set = 0; Set < MaxUVChannels; ++Set)
		{
			if (!Select(UVWeightIndex(Set, 0), [Set](FUVRoots& UV) -> int32& { return UV.Weights[Set]; }))
			{
				return false;
			}
		}
		if (Channel == EChannel::Mask)
		{
			// Each connected branch gets its own neutral values. Only
			// disconnected inputs inherit values from the default branch.
			auto SelectMask = [&](int32 FFactors::*Field, int32 Index, float Default)
			{
				FNode Node;
				Node.Op = Switch.Op;
				bool bUsed = false;
				for (int32 I = 0; I < UE_ARRAY_COUNT(Switch.Pins); ++I)
				{
					Node.Inputs[I] = Branches[I].*Field;
					bUsed |= Node.Inputs[I] != INDEX_NONE;
				}
				if (!bUsed)
				{
					return true;
				}
				int32 Fallback = INDEX_NONE;
				for (int32 I = 0; I < UE_ARRAY_COUNT(Switch.Pins); ++I)
				{
					if (Choices[I] && Node.Inputs[I] == INDEX_NONE)
					{
						if (Fallback == INDEX_NONE)
						{
							Fallback = Index == INDEX_NONE ? Scalar(Default)
							                               : Literal(EOperation::RGBA, DefaultTransform(Index));
							if (Fallback == INDEX_NONE)
							{
								return false;
							}
						}
						Node.Inputs[I] = Fallback;
					}
				}
				Out.*Field = SharedUVSwitch(Node);
				return Out.*Field != INDEX_NONE;
			};
			return SelectMask(&FFactors::Weights, MaskWeights, 0.f) && SelectMask(&FFactors::Second, MaskTarget, 0.f) &&
			       SelectMask(&FFactors::Mix, INDEX_NONE, 0.f) &&
			       SelectMask(&FFactors::TargetOffset, INDEX_NONE, 0.f) &&
			       SelectMask(&FFactors::Gain, INDEX_NONE, 1.f) && SelectMask(&FFactors::Uniform, INDEX_NONE, 0.f);
		}
		if (!bHasUniform)
		{
			// A pure sample stays a pure sample, including a masked alpha.
			return true;
		}
		FNode Node;
		Node.Op = Switch.Op;
		int32 Identity = INDEX_NONE;
		for (int32 I = 0; I < UE_ARRAY_COUNT(Switch.Pins); ++I)
		{
			if (Switch.Pins[I] && Switch.Pins[I]->Expression)
			{
				int32 Value = Branches[I].Uniform;
				if (Value == INDEX_NONE)
				{
					// A bare sample has unit tint.
					if (Identity == INDEX_NONE)
					{
						Identity = Scalar(1.f);
						if (Identity == INDEX_NONE)
						{
							return false;
						}
					}
					Value = Identity;
				}
				Node.Inputs[I] = Value;
			}
		}
		Out.Uniform = Append(Node);
		return Out.Uniform != INDEX_NONE;
	}

	int32 CoverageWeights(const FFactors& Value)
	{
		if (Value.Weights != INDEX_NONE)
		{
			return Value.Weights;
		}
		return Literal(EOperation::RGBA,
		               Value.Sampled() ? DefaultTransform(MaskWeights) : FLinearColor(0.f, 0.f, 0.f, 0.f));
	}

	int32 MaskLerp(int32 A, int32 B, int32 Alpha)
	{
		FNode Blend;
		Blend.Op = EOperation::Lerp;
		Blend.Inputs[0] = A;
		Blend.Inputs[1] = B;
		Blend.Inputs[2] = Alpha;
		return A != INDEX_NONE && B != INDEX_NONE && Alpha != INDEX_NONE ? Append(Blend) : INDEX_NONE;
	}

	// Fold an inner affine expression only when the next operation
	// needs both projections. Keep the final interpolation, gain and
	// offset in the pixel shader to preserve the clip boundary.
	bool FoldMask(FFactors& Value)
	{
		if (!Value.Sampled())
		{
			return true;
		}
		int32 Weights = CoverageWeights(Value);
		int32 Offset = INDEX_NONE;
		if (Value.Mix != INDEX_NONE)
		{
			Weights = MaskLerp(Weights, Value.Second, Value.Mix);
			if (Value.TargetOffset != INDEX_NONE)
			{
				Offset = Binary(EOperation::Multiply, Value.TargetOffset, Value.Mix);
				if (Offset == INDEX_NONE)
				{
					return false;
				}
			}
		}
		if (Value.Gain != INDEX_NONE)
		{
			Weights = Binary(EOperation::Multiply, Weights, Value.Gain);
			if (Offset != INDEX_NONE)
			{
				Offset = Binary(EOperation::Multiply, Offset, Value.Gain);
				if (Offset == INDEX_NONE)
				{
					return false;
				}
			}
		}
		if (Offset != INDEX_NONE)
		{
			Value.Uniform = Value.Uniform == INDEX_NONE ? Offset : Binary(EOperation::Add, Offset, Value.Uniform);
			if (Value.Uniform == INDEX_NONE)
			{
				return false;
			}
		}
		Value.Weights = Weights;
		Value.Gain = Value.Second = Value.Mix = Value.TargetOffset = INDEX_NONE;
		return Weights != INDEX_NONE;
	}

	bool CombineMask(EOperation Op, FFactors& A, FFactors& B, FFactors& Out, int32 Alpha = INDEX_NONE)
	{
		if (Op == EOperation::Multiply || Op == EOperation::Divide)
		{
			if (B.Sampled() && (Op == EOperation::Divide || A.Sampled()))
			{
				return false;
			}
			Out = B.Sampled() ? B : A;
			const int32 Factor = B.Sampled() ? A.Uniform : B.Uniform;
			if (Out.Sampled())
			{
				Out.Gain = Out.Gain == INDEX_NONE && Op == EOperation::Multiply
				               ? Factor
				               : Binary(Op, Out.Gain == INDEX_NONE ? Scalar(1.f) : Out.Gain, Factor);
				if (Out.Gain == INDEX_NONE)
				{
					return false;
				}
			}
			if (Out.Uniform != INDEX_NONE)
			{
				Out.Uniform = Binary(Op, Out.Uniform, Factor);
				return Out.Uniform != INDEX_NONE;
			}
			return true;
		}

		const bool bBoth = A.Sampled() && B.Sampled();
		if ((bBoth && !A.SameSample(B)) || ((bBoth || Op == EOperation::Lerp) && (!FoldMask(A) || !FoldMask(B))))
		{
			return false;
		}
		Out = A.Sampled() ? A : B;
		if (Op == EOperation::Lerp)
		{
			if (!Out.Sampled())
			{
				Out.Uniform = MaskLerp(A.Uniform, B.Uniform, Alpha);
				return Out.Uniform != INDEX_NONE;
			}
			Out.Weights = CoverageWeights(A);
			Out.Second = CoverageWeights(B);
			Out.Mix = Alpha;
			Out.Uniform = A.Uniform;
			Out.TargetOffset = B.Uniform;
			if (A.Uniform != INDEX_NONE)
			{
				Out.TargetOffset =
				    Binary(EOperation::Subtract, B.Uniform == INDEX_NONE ? Scalar(0.f) : B.Uniform, A.Uniform);
				if (Out.TargetOffset == INDEX_NONE)
				{
					return false;
				}
			}
			return Out.Weights != INDEX_NONE && Out.Second != INDEX_NONE && Out.Mix != INDEX_NONE;
		}
		if (bBoth)
		{
			Out.Weights = Binary(Op, A.Weights, B.Weights);
			if (Out.Weights == INDEX_NONE)
			{
				return false;
			}
		}
		else if (B.Sampled() && Op == EOperation::Subtract)
		{
			Out.Gain = Out.Gain == INDEX_NONE ? Scalar(-1.f) : Binary(EOperation::Subtract, Scalar(0.f), Out.Gain);
			if (Out.Gain == INDEX_NONE)
			{
				return false;
			}
		}
		if (A.Uniform != INDEX_NONE || B.Uniform != INDEX_NONE)
		{
			const int32 Left = A.Uniform != INDEX_NONE ? A.Uniform : Scalar(0.f);
			Out.Uniform = Binary(Op, Left, B.Uniform != INDEX_NONE ? B.Uniform : Scalar(0.f));
			return Out.Uniform != INDEX_NONE;
		}
		return true;
	}

	// Reuse only a matching sample across all permutations. A separate
	// linear mask owns its sampler, UV expressions and parameter table.
	bool BindMask(const FFactors& Mask, const FFactors& RGB, const FFactors& ORM, const FFactors& Emission,
	              FProgram& Out)
	{
		if (!Mask.Sampled() || Mask.SameSample(RGB))
		{
			return true;
		}
		const bool bORM = ORM.Sampled() && Mask.SameSample(ORM);
		if (bORM || (Emission.Sampled() && Mask.SameSample(Emission)))
		{
			const FLinearColor Source = bORM ? FLinearColor(1.f, 0.f, 0.f, 0.f) : FLinearColor(0.f, 1.f, 0.f, 0.f);
			Out.Transforms[PackedMask] = Literal(EOperation::RGBA, Source);
			return Out.Transforms[PackedMask] != INDEX_NONE;
		}
		for (uint16 Binding : Mask.Samples.Slots)
		{
			if (!MaskSamples.Contains(Binding))
			{
				return false;
			}
		}
		SamplerMask |= CoverageSampler;
		return StoreRole(Out, CoverageRole, Mask);
	}

	bool StoreMask(const FFactors& Value, FProgram& Out)
	{
		Out.Transforms[MaskWeights] = Value.Sampled() ? Value.Weights : CoverageWeights(Value);
		Out.Transforms[MaskTarget] = Value.Second;
		if (!Value.Sampled() && Out.Transforms[MaskWeights] == INDEX_NONE)
		{
			return false;
		}
		if (Value.Mix == INDEX_NONE && Value.Gain == INDEX_NONE && Value.Uniform == INDEX_NONE)
		{
			return true;
		}
		auto Control = [&](int32 Input, float Default) { return Input != INDEX_NONE ? Input : Scalar(Default); };
		const int32 Mix = Control(Value.Mix, 0.f);
		const int32 First = Binary(EOperation::Append, Mix, Control(Value.TargetOffset, 0.f));
		const int32 Gain = Control(Value.Gain, 1.f);
		const int32 Second = Binary(EOperation::Append, Gain, Control(Value.Uniform, 0.f));
		Out.Transforms[MaskSettings] = Binary(EOperation::Append, First, Second);
		return Out.Transforms[MaskSettings] != INDEX_NONE;
	}

	bool MaskSample(const UMaterial& Material, UMaterialExpression* Expression, int32 Component, FFactors& Out,
	                int32 Level)
	{
		if (Component < 1 || Component > 4)
		{
			return false;
		}
		if (Component != 4)
		{
			FLinearColor Weights(0.f, 0.f, 0.f, 0.f);
			Weights.Component(Component - 1) = 1.f;
			Out.Weights = Literal(EOperation::RGBA, Weights);
			if (Out.Weights == INDEX_NONE)
			{
				return false;
			}
		}
		FExpressionInput RGB;
		RGB.Expression = Expression;
		if (const auto* Atlas = Exact<UMaterialExpressionCurveAtlasRowParameter>(Expression))
		{
			return ReadAtlas(Material, *Atlas, RGB, EChannel::Color, Out);
		}
		return ReadSample(Material, RGB, EChannel::Mask, Out, Level);
	}

	bool ReadMask(const UMaterial& Material, const FExpressionInput& Pin, FFactors& Out, int32 Level)
	{
		const auto IsSample = [](const UMaterialExpression* Expression)
		{
			return Exact<UMaterialExpressionTextureSampleParameter2D>(Expression) ||
			       Exact<UMaterialExpressionTextureSample>(Expression) ||
			       Exact<UMaterialExpressionCurveAtlasRowParameter>(Expression);
		};
		const auto* Expression = Pin.Expression;
		if (IsSample(Expression))
		{
			const int32 N = Pin.OutputIndex;
			return N >= 1 && N <= 4 && Pin.Mask == 1 && Pin.MaskR == (N == 1) && Pin.MaskG == (N == 2) &&
			       Pin.MaskB == (N == 3) && Pin.MaskA == (N == 4) &&
			       MaskSample(Material, Pin.Expression, N, Out, Level);
		}
		if (FullOutput(Pin))
		{
			if (const auto* Mask = Exact<UMaterialExpressionComponentMask>(Expression))
			{
				TGuardValue<FInvocation*> Scope(Graph.Current, Graph.Current);
				const auto* Source = Resolve(Mask->Input);
				if (Source && IsSample(Source->Expression))
				{
					const bool bRGBA = Source->OutputIndex == 5 && Source->Mask == 1 && Source->MaskR == 1 &&
					                   Source->MaskG == 1 && Source->MaskB == 1 && Source->MaskA == 1 &&
					                   !Exact<UMaterialExpressionCurveAtlasRowParameter>(Source->Expression);
					const bool bRGB = Source->OutputIndex == 0 && !Mask->A && Source->MaskR == Source->Mask &&
					                  Source->MaskG == Source->Mask && Source->MaskB == Source->Mask && !Source->MaskA;
					const uint8 Bits = ChannelBits(Mask->R, Mask->G, Mask->B, Mask->A);
					Consumed.Add(Expression);
					return (bRGB || bRGBA) && FPlatformMath::CountBits(uint32(Bits)) == 1 &&
					       MaskSample(Material, Source->Expression, FPlatformMath::CountTrailingZeros(uint32(Bits)) + 1,
					                  Out, Level);
				}
			}
			auto Read = [&](const FExpressionInput& Input, float Default, FFactors& Value)
			{ return FactorsFor(Material, Input, Default, EChannel::Mask, Value, Level + 1); };
			auto Pair = [&](const auto& Node, EOperation Op, int32 Alpha = INDEX_NONE)
			{
				Consumed.Add(Expression);
				FFactors Left, Right;
				return Read(Node.A, Node.ConstA, Left) && Read(Node.B, Node.ConstB, Right) &&
				       CombineMask(Op, Left, Right, Out, Alpha);
			};
			if (const auto* Add = Exact<UMaterialExpressionAdd>(Expression))
			{
				return Pair(*Add, EOperation::Add);
			}
			if (const auto* Sub = Exact<UMaterialExpressionSubtract>(Expression))
			{
				return Pair(*Sub, EOperation::Subtract);
			}
			if (const auto* Mul = Exact<UMaterialExpressionMultiply>(Expression))
			{
				return Pair(*Mul, EOperation::Multiply);
			}
			if (const auto* Div = Exact<UMaterialExpressionDivide>(Expression))
			{
				return Pair(*Div, EOperation::Divide);
			}
			if (const auto* Inverse = Exact<UMaterialExpressionOneMinus>(Expression))
			{
				Consumed.Add(Expression);
				FFactors One, Value;
				One.Uniform = Scalar(1.f);
				return One.Uniform != INDEX_NONE && Inverse->Input.Expression && Read(Inverse->Input, 0.f, Value) &&
				       CombineMask(EOperation::Subtract, One, Value, Out);
			}
			if (const auto* Blend = Exact<UMaterialExpressionLinearInterpolate>(Expression))
			{
				const int32 Alpha = Operand(Blend->Alpha, Blend->ConstAlpha);
				return Widths.IsValidIndex(Alpha) && Widths[Alpha] == 1 && Pair(*Blend, EOperation::Lerp, Alpha);
			}
		}
		Out.Uniform = ExpressionIndex(Pin, EPin::Operand);
		return Widths.IsValidIndex(Out.Uniform) && Widths[Out.Uniform] == 1;
	}

	// A switch may move across the sample boundary only when all
	// branches use the same sampler role and particle channels.
	bool FactorsFor(const UMaterial& Material, const FExpressionInput& Input, float Default, EChannel Channel,
	                FFactors& Out, int32 Level)
	{
		if (Level >= 64 || --FactorBudget < 0)
		{
			return false;
		}
		if (!Input.Expression)
		{
			Out.Uniform = Scalar(Default);
			return Out.Uniform != INDEX_NONE;
		}
		TGuardValue<FInvocation*> Scope(Graph.Current, Graph.Current);
		const auto* Pin = Resolve(Input);
		if (!Pin)
		{
			return false;
		}
		const auto* Expression = Pin->Expression;
		if (const auto* Formal = Exact<UMaterialExpressionFunctionInput>(Expression))
		{
			const auto* Argument = Graph.Bind(*Formal);
			// A vector-valued preview must not turn into four independent
			// gains when it multiplies a scalar mask channel.
			if (!FullOutput(*Pin) || !Argument || Formal->InputType > FunctionInput_Vector4 ||
			    (Channel == EChannel::Mask && Formal->InputType != FunctionInput_Scalar))
			{
				return false;
			}
			if (!Argument->Expression)
			{
				Out.Uniform = DefaultInput(*Formal);
				return Out.Uniform != INDEX_NONE;
			}
			if (!FactorsFor(Material, *Argument, 1.0f, Channel, Out, Level + 1))
			{
				return false;
			}
			if (Out.Sampled() || Out.bParticle)
			{
				// A numeric conversion must never reassign sampled channels.
				const bool bVector = Channel == EChannel::Color || Channel == EChannel::Normal;
				return Formal->InputType == (bVector ? FunctionInput_Vector3 : FunctionInput_Scalar);
			}
			Out.Uniform = ConvertInput(Out.Uniform, Formal->InputType);
			return Out.Uniform != INDEX_NONE;
		}
		FSwitchInputs Switch;
		if ((Channel == EChannel::Mask || !Material.GetReferencedTextures().IsEmpty() ||
		     !Material.GetCachedExpressionData().ReferencedExternalCodeExpressionClasses.IsEmpty()) &&
		    Switch.Read(Expression))
		{
			Consumed.Add(Expression);
			return FullOutput(*Pin) && SwitchFactors(Material, Switch, Channel, Out, Level);
		}
		if (Channel == EChannel::Mask)
		{
			return ReadMask(Material, *Pin, Out, Level);
		}
		if (Exact<UMaterialExpressionTextureSampleParameter2D>(Expression) ||
		    Exact<UMaterialExpressionTextureSample>(Expression))
		{
			return ReadSample(Material, *Pin, Channel, Out, Level);
		}
		if (const auto* Atlas = Exact<UMaterialExpressionCurveAtlasRowParameter>(Expression))
		{
			return ReadAtlas(Material, *Atlas, *Pin, Channel, Out);
		}
		if (ParticleColor(*Expression))
		{
			if (Channel != EChannel::Color && Channel != EChannel::Alpha)
			{
				return false;
			}
			if (Channel == EChannel::Alpha
			        ? (Pin->OutputIndex != 4 || Pin->Mask != 1 || Pin->MaskR || Pin->MaskG || Pin->MaskB || !Pin->MaskA)
			        : (Pin->OutputIndex != 0 ||
			           (Pin->Mask && (!Pin->MaskR || !Pin->MaskG || !Pin->MaskB || Pin->MaskA))))
			{
				return false;
			}
			Consumed.Add(Expression);
			Out.bParticle = true;
			return true;
		}
		if (const auto* Product = Exact<UMaterialExpressionMultiply>(Expression))
		{
			FFactors Left, Right;
			if (!FullOutput(*Pin) || !FactorsFor(Material, Product->A, Product->ConstA, Channel, Left, Level + 1) ||
			    !FactorsFor(Material, Product->B, Product->ConstB, Channel, Right, Level + 1) ||
			    (Left.Sampled() && Right.Sampled()) || (Left.bParticle && Right.bParticle))
			{
				return false;
			}
			Consumed.Add(Product);
			Out.Samples = Left.Sampled() ? Left.Samples : Right.Samples;
			Out.UV = Left.Sampled() ? Left.UV : Right.UV;
			Out.bParticle = Left.bParticle || Right.bParticle;
			if (Left.Uniform == INDEX_NONE || Right.Uniform == INDEX_NONE)
			{
				Out.Uniform = Left.Uniform == INDEX_NONE ? Right.Uniform : Left.Uniform;
				return true;
			}
			Out.Uniform = Binary(EOperation::Multiply, Left.Uniform, Right.Uniform);
			return Out.Uniform != INDEX_NONE;
		}
		Out.Uniform = ExpressionIndex(*Pin, EPin::Operand);
		return Out.Uniform != INDEX_NONE;
	}

	template <typename T> int32 TreeSwitch(const FSwitchInputs& Switch, T Read)
	{
		FNode Selection;
		Selection.Op = Switch.Op;
		for (int32 I = 0; I < UE_ARRAY_COUNT(Switch.Pins); ++I)
		{
			const auto* Branch = Switch.Pins[I];
			if (Branch && Branch->Expression)
			{
				Selection.Inputs[I] = Read(*Branch);
				if (Selection.Inputs[I] == INDEX_NONE)
				{
					return INDEX_NONE;
				}
			}
		}
		return SharedUVSwitch(Selection);
	}

	// Resolve switches per pin so unrelated device choices do not
	// multiply the number of complete SpeedTree configurations.
	int32 TreeInput(const FExpressionInput& Input, float Default, float Maximum, int32 Level)
	{
		if (Level >= 64 || --FactorBudget < 0)
		{
			return INDEX_NONE;
		}
		if (!Input.Expression)
		{
			return ValidTreeChoice(Default, Maximum) ? Scalar(Default) : INDEX_NONE;
		}
		TGuardValue<FInvocation*> Scope(Graph.Current, Graph.Current);
		const auto* Pin = Forward(Input, FunctionInput_Scalar);
		if (!Pin || !FullOutput(*Pin))
		{
			return INDEX_NONE;
		}
		Consumed.Add(Pin->Expression);
		FSwitchInputs Switch;
		if (Switch.Read(Pin->Expression))
		{
			return TreeSwitch(Switch, [&](const FExpressionInput& Choice)
			                  { return TreeInput(Choice, Default, Maximum, Level + 1); });
		}
		if (const auto* Value = Exact<UMaterialExpressionConstant>(Pin->Expression))
		{
			return ValidTreeChoice(Value->R, Maximum) ? Scalar(Value->R) : INDEX_NONE;
		}
		const auto* Parameter = Exact<UMaterialExpressionScalarParameter>(Pin->Expression);
		if (!Parameter || !ValidTreeChoice(Parameter->DefaultValue, Maximum))
		{
			return INDEX_NONE;
		}
		return ExpressionIndex(*Pin, EPin::Operand);
	}

	int32 TreeBending(const FExpressionInput& Input)
	{
		int32 RGB = ExpressionIndex(Input, EPin::Operand);
		if (!Widths.IsValidIndex(RGB))
		{
			return INDEX_NONE;
		}
		if (Widths[RGB] == 1)
		{
			const int32 Pair = Binary(EOperation::Append, RGB, RGB);
			RGB = Binary(EOperation::Append, Pair, RGB);
		}
		else if (Widths[RGB] == 4)
		{
			RGB = Channels(RGB, 7);
		}
		else if (Widths[RGB] != 3)
		{
			return INDEX_NONE;
		}
		return Binary(EOperation::Append, RGB, Scalar(1.f));
	}

	// Use the host default on a connected branch that omits this
	// control. A disconnected pin inherits the switch's first branch.
	bool SelectTreeControl(const FNode& Modes, FNode& Values, int32 Index, int32& Root)
	{
		bool bUsed = false;
		for (int32 Value : Values.Inputs)
		{
			bUsed |= Value != INDEX_NONE;
		}
		if (!bUsed)
		{
			return true;
		}
		int32 Fallback = INDEX_NONE;
		for (int32 I = 0; I < UE_ARRAY_COUNT(Modes.Inputs); ++I)
		{
			if (Modes.Inputs[I] != INDEX_NONE && Values.Inputs[I] == INDEX_NONE)
			{
				if (Fallback == INDEX_NONE)
				{
					Fallback = Literal(EOperation::RGBA, DefaultTransform(Index));
					if (Fallback == INDEX_NONE)
					{
						return false;
					}
				}
				Values.Inputs[I] = Fallback;
			}
		}
		Root = SharedUVSwitch(Values);
		return Root != INDEX_NONE;
	}

	int32 TreeOffset(const FExpressionInput& Input, int32 Level, int32& Bend, int32& Facing)
	{
		if (Level >= 64 || --FactorBudget < 0)
		{
			return INDEX_NONE;
		}
		TGuardValue<FInvocation*> Scope(Graph.Current, Graph.Current);
		const auto* Pin = Forward(Input, FunctionInput_Vector3);
		if (!Pin || !FullOutput(*Pin))
		{
			return INDEX_NONE;
		}
		Consumed.Add(Pin->Expression);
		FSwitchInputs Switch;
		if (Switch.Read(Pin->Expression))
		{
			FNode Modes, Bends, Thresholds;
			Modes.Op = Bends.Op = Thresholds.Op = Switch.Op;
			for (int32 I = 0; I < UE_ARRAY_COUNT(Switch.Pins); ++I)
			{
				const auto* Branch = Switch.Pins[I];
				if (Branch && Branch->Expression)
				{
					Modes.Inputs[I] = TreeOffset(*Branch, Level + 1, Bends.Inputs[I], Thresholds.Inputs[I]);
					if (Modes.Inputs[I] == INDEX_NONE)
					{
						return INDEX_NONE;
					}
				}
			}
			if (!SelectTreeControl(Modes, Bends, TreeBend, Bend) ||
			    !SelectTreeControl(Modes, Thresholds, TreeFacing, Facing))
			{
				return INDEX_NONE;
			}
			return SharedUVSwitch(Modes);
		}

		const auto* Node = Exact<UMaterialExpressionSpeedTree>(Pin->Expression);
		if (!Node)
		{
			return INDEX_NONE;
		}
		static_assert(STG_Branch == 0 && STG_Billboard == 4 && STW_None == 0 && STW_BestPlus == 6 && STLOD_Pop == 0 &&
		              STLOD_Smooth == 1);
		if (Node->ExtraBendWS.Expression)
		{
			Bend = TreeBending(Node->ExtraBendWS);
			if (Bend == INDEX_NONE)
			{
				return INDEX_NONE;
			}
		}

		// Preserve the threshold even for non-billboard defaults. A
		// geometry parameter may select billboard mode after loading.
		if (!ValidTreeThreshold(Node->BillboardThreshold))
		{
			return INDEX_NONE;
		}
		if (Node->BillboardThreshold != TreeBillboardThreshold)
		{
			// Match the precision of UE 5.6's %g literal in the native
			// SpeedTree shader, including values that round up to one.
			const float Threshold = FCString::Atof(*FString::Printf(TEXT("%g"), Node->BillboardThreshold));
			Facing = Literal(EOperation::RGBA, FLinearColor(Threshold, 0.f, 0.f, 0.f));
			if (Facing == INDEX_NONE)
			{
				return INDEX_NONE;
			}
		}
		const FLinearColor Values(float(Node->GeometryType.GetValue()), float(Node->WindType.GetValue()),
		                          float(Node->LODType.GetValue()), Node->bAccurateWindVelocities ? 1.f : 0.f);
		if (!Node->GeometryInput.Expression && !Node->WindInput.Expression && !Node->LODInput.Expression)
		{
			return ValidTreeControl(Values) ? Literal(EOperation::RGBA, Values) : INDEX_NONE;
		}
		const int32 Geometry = TreeInput(Node->GeometryInput, Values.R, 4.f, Level);
		const int32 Wind = TreeInput(Node->WindInput, Values.G, 6.f, Level);
		const int32 Lod = TreeInput(Node->LODInput, Values.B, 1.f, Level);
		const int32 First = Binary(EOperation::Append, Geometry, Wind);
		const int32 Last = Binary(EOperation::Append, Lod, Scalar(Values.A));
		return Binary(EOperation::Append, First, Last);
	}

	bool CompileTextureSurface(const UMaterial& Material, FProgram& Out)
	{
		FTextureSurface Requested{};
		if (!TextureSettings(Material, Requested))
		{
			return false;
		}
		const auto& Data = *Material.GetEditorOnlyData();
		FFactors RGB, Emission, Alpha, Transparent;
		uint32 Lighting = 0;
		if (!CompileColors(Material, Requested, Out, RGB, Emission, Transparent, Lighting))
		{
			return false;
		}
		const bool bTransparent = UsesOpacity(Requested.Blend);
		const bool bHasMask =
		    Requested.Blend == ESurfaceBlend::Masked ||
		    (bTransparent && (Data.OpacityMask.Expression || Data.OpacityMask.UseConstant ||
		                      Material.OpacityMaskClipValue != DefaultMaskClip || Material.bUseAlphaToCoverage));
		if (bHasMask)
		{
			Out.ClipValue = Material.OpacityMaskClipValue;
			const auto& Mask = Data.OpacityMask;
			if (Requested.bHasTexture)
			{
				const float Default = Mask.UseConstant
				                          ? Mask.Constant
				                          : FMaterialAttributeDefinitionMap::GetDefaultValue(MP_OpacityMask).X;
				if ((Mask.UseConstant && Mask.Expression) ||
				    !FactorsFor(Material, Mask, Default, EChannel::Mask, Alpha, 0))
				{
					return false;
				}
				Requested.bSampleAlpha = true;
				if (!StoreMask(Alpha, Out))
				{
					return false;
				}
			}
			else
			{
				// A lit shader already uses A for roughness. A solid
				// unlit shader can instead drive its coverage from A.
				if ((Requested.bLit && !Lighting) || (Mask.UseConstant && Mask.Expression))
				{
					return false;
				}
				Out.Opacity = Operand(Mask, Mask.UseConstant
				                                ? Mask.Constant
				                                : FMaterialAttributeDefinitionMap::GetDefaultValue(MP_OpacityMask).X);
				if (Out.Opacity == INDEX_NONE)
				{
					return false;
				}
			}
		}
		uint32 BlendOptions = 0;
		if ((!Requested.bLit || Lighting) &&
		    !CompileUnlitOpacity(Material, Transparent, bHasMask, Requested, Out, BlendOptions))
		{
			return false;
		}
		FFactors ORM;
		if (Requested.bLit || Lighting)
		{
			const int32 UnlitAlpha = Out.Opacity;
			if (!LitMaps(Material, Requested, Out, ORM))
			{
				return false;
			}
			if (Lighting)
			{
				Out.AlternateLightingAlpha = UnlitAlpha;
				if (!Requested.bLit)
				{
					Swap(Out.Opacity, Out.AlternateLightingAlpha);
				}
			}
		}
		if (bHasMask && Requested.bHasTexture && !BindMask(Alpha, RGB, ORM, Emission, Out))
		{
			return false;
		}
		if (Data.WorldPositionOffset.Expression)
		{
			if (!Requested.SupportsSpeedTree() || Material.GetUsageByFlag(MATUSAGE_SkeletalMesh) ||
			    Material.GetUsageByFlag(MATUSAGE_MorphTargets))
			{
				return false;
			}
			Out.Transforms[TreeControl] =
			    TreeOffset(Data.WorldPositionOffset, 0, Out.Transforms[TreeBend], Out.Transforms[TreeFacing]);
			if (Out.Transforms[TreeControl] == INDEX_NONE)
			{
				return false;
			}
		}
		if ((RGB.Sampled() && !StoreRole(Out, 0, RGB)) || Out.Color == INDEX_NONE || Out.Opacity == INDEX_NONE ||
		    !SupportsUsage(Material, Requested) ||
		    !HasAdditiveBindings(Material.GetCachedExpressionData(), TextureParameters,
		                         Requested.bParticle || Requested.bParticleOpacity, true))
		{
			return false;
		}
		// UE can also treat a masked material with a white mask as opaque.
		const bool bOpaque = Material.GetBlendMode() == BLEND_Opaque;
		const bool bInactive = bHasMask && (bTransparent || bOpaque);
		const uint8 Id =
		    bOpaque ? SurfacePermutation(Requested, ESurfaceBlend::Opaque, Requested.bTwoSided, BlendOptions | Lighting)
		            : FindTextureSurface(Requested);
		if (!Id)
		{
			return false;
		}
		uint8 Selector[SurfaceSelectorSize];
		const uint32 Flags = SamplerMask | BlendOptions | Lighting |
		                     (Material.bUseAlphaToCoverage ? AlphaToCoverage : 0) | (bInactive ? InactiveMask : 0);
		WriteSurfaceSelector(Id, Flags, Selector);
		Out.Template.Append(Selector, UE_ARRAY_COUNT(Selector));
		return true;
	}

	bool ReadColor(const UMaterial& Material, bool bBaseColor, FFactors& Result)
	{
		const auto& Data = *Material.GetEditorOnlyData();
		const auto& Pin = bBaseColor ? Data.BaseColor : Data.EmissiveColor;
		if (Pin.Expression)
		{
			return !Pin.UseConstant && FactorsFor(Material, Pin, 1.f, EChannel::Color, Result, 0);
		}
		const FVector4f Default =
		    FMaterialAttributeDefinitionMap::GetDefaultValue(bBaseColor ? MP_BaseColor : MP_EmissiveColor);
		Result.Uniform =
		    Literal(EOperation::RGB, Pin.UseConstant ? Pin.Constant : FLinearColor(Default.X, Default.Y, Default.Z));
		return Result.Uniform != INDEX_NONE;
	}

	// Keep sample roles stable across instance shading changes. A common
	// sample needs only the primary binding regardless of its two tints.
	bool CompileColors(const UMaterial& Material, FTextureSurface& Recipe, FProgram& Out, FFactors& RGB,
	                   FFactors& Emission, FFactors& Transparent, uint32& Lighting)
	{
		const auto& Data = *Material.GetEditorOnlyData();
		FFactors Current, Other;
		if (!ReadColor(Material, Recipe.bLit, Current))
		{
			return false;
		}
		const auto& Opacity = Data.Opacity;
		const bool bHasOpacity = Opacity.Expression || Opacity.UseConstant;
		if (bHasOpacity)
		{
			const float Default =
			    Opacity.UseConstant ? Opacity.Constant : FMaterialAttributeDefinitionMap::GetDefaultValue(MP_Opacity).X;
			if ((Opacity.Expression && Opacity.UseConstant) ||
			    !FactorsFor(Material, Opacity, Default, EChannel::Alpha, Transparent, 0))
			{
				return false;
			}
		}
		const bool bOtherPin = Recipe.bLit ? Data.EmissiveColor.Expression || Data.EmissiveColor.UseConstant
		                                   : Data.BaseColor.Expression || Data.BaseColor.UseConstant ||
		                                         Data.Roughness.Expression || Data.Roughness.UseConstant;
		FTextureSurface Mesh = Recipe;
		Mesh.Blend = ESurfaceBlend::Opaque;
		const bool bLighting = !Recipe.bUI && !Current.bParticle && !Transparent.bParticle &&
		                       (!(Recipe.bNormal || Recipe.bORM) || bOtherPin) && SupportsUsage(Material, Mesh);
		if (bLighting)
		{
			if (!ReadColor(Material, !Recipe.bLit, Other) || Other.bParticle)
			{
				return false;
			}
			Lighting = LightingInputs;
			if (Current.Sampled())
			{
				Lighting |= Recipe.bLit ? BaseColorSample : EmissiveSample;
			}
			if (Other.Sampled())
			{
				Lighting |= Recipe.bLit ? EmissiveSample : BaseColorSample;
			}
			Out.AlternateColor = Other.Uniform == INDEX_NONE ? Scalar(1.f) : Other.Uniform;
			if (Out.AlternateColor == INDEX_NONE)
			{
				return false;
			}
		}
		else if (bOtherPin || (Recipe.bLit && bHasOpacity))
		{
			return false;
		}
		if (Current.Sampled() && Other.Sampled() && !Other.SameSample(Current))
		{
			RGB = Recipe.bLit ? Current : Other;
			Emission = Recipe.bLit ? Other : Current;
			if (!StoreRole(Out, EmissionRole, Emission))
			{
				return false;
			}
			SamplerMask |= EmissionSampler;
		}
		else
		{
			RGB = Current.Sampled() ? Current : Other;
		}
		if (Transparent.Sampled() && !Transparent.SameSample(RGB))
		{
			if (!Emission.Sampled() || !Transparent.SameSample(Emission))
			{
				return false;
			}
			Lighting |= OpacityEmission;
		}
		Recipe.bHasTexture = RGB.Sampled();
		Recipe.bParticle = Current.bParticle;
		Out.Kind = Recipe.bHasTexture ? EKind::AdditiveTexture : EKind::SolidColor;
		Out.Color = Current.Uniform == INDEX_NONE ? Scalar(1.f) : Current.Uniform;
		return Out.Color != INDEX_NONE;
	}

	// Preserve the two UE inputs independently. Only the active root
	// supplies tint A to the installed shader.
	bool CompileUnlitOpacity(const UMaterial& Material, const FFactors& Transparent, bool bHasMask,
	                         FTextureSurface& Requested, FProgram& Out, uint32& BlendOptions)
	{
		const bool bTransparent = UsesOpacity(Requested.Blend);
		const auto& Opacity = Material.GetEditorOnlyData()->Opacity;
		const bool bHasOpacity = Opacity.Expression || Opacity.UseConstant;
		if (bTransparent)
		{
			Requested.bSampleAlpha = Transparent.Sampled();
			Requested.bParticleOpacity = Transparent.bParticle;
		}
		if (!Transparent.bParticle)
		{
			FTextureSurface Unlit = Requested;
			Unlit.bLit = false;
			BlendOptions = BlendInputFlags(Material, Unlit, Transparent.Sampled());
		}
		if (!BlendOptions && (bTransparent ? bHasMask : bHasOpacity))
		{
			return false;
		}

		// A solid mask occupies tint A. Textured masks have their own
		// controls. The opacity pin never supplies implicit coverage.
		int32 Coverage = Out.Opacity;
		int32 Fade = Transparent.Uniform;
		const bool bWhiteCoverage = (!bTransparent || BlendOptions) && Coverage == INDEX_NONE;
		const bool bWhiteFade = (bTransparent || BlendOptions) && Fade == INDEX_NONE;
		if (bWhiteCoverage || bWhiteFade)
		{
			// Unconnected opacity and coverage both default to one.
			// Share that literal so a switch costs no extra graph node.
			const int32 White = Scalar(1.f);
			if (White == INDEX_NONE)
			{
				return false;
			}
			Coverage = bWhiteCoverage ? White : Coverage;
			Fade = bWhiteFade ? White : Fade;
		}
		Out.Opacity = bTransparent ? Fade : Coverage;
		if (BlendOptions)
		{
			Out.AlternateAlpha = bTransparent ? Coverage : Fade;
		}
		return true;
	}

	/** @brief Split one RGB sample from the uniform tint and opacity.
	 * @param Material Two-sided additive surface with registered nodes.
	 * @param Out Receives the texture binding and two numeric roots.
	 * @return False for a hidden dependency or unsupported connection.
	 * @validation SampleTexture checks UV, sampler and texture identity.
	 * The surface encoder checks output widths for every permutation.
	 */
	bool CompileAdditive(const UMaterial& Material, FProgram& Out)
	{
		const auto& Data = *Material.GetEditorOnlyData();
		const auto& Emissive = Data.EmissiveColor;
		const auto& Opacity = Data.Opacity;
		if (Emissive.UseConstant || !Graph.Current->Members.Contains(Emissive.Expression) ||
		    (Opacity.Expression && Opacity.UseConstant))
		{
			return false;
		}

		// The installed shader evaluates the sample and its multiply.
		// Removing them from the local set prevents either numeric root
		// from reading a per-pixel value, including through a shared node.
		const auto* Product = Exact<UMaterialExpressionMultiply>(Emissive.Expression);
		const FExpressionInput* Sample = &Emissive;
		const FExpressionInput* Tint = nullptr;
		float ConstantTint = 1.0f;
		if (Product)
		{
			if (!FullOutput(Emissive))
			{
				return false;
			}
			Graph.Current->Members.Remove(Product);
			const bool bSampleFirst = Graph.Current->Members.Contains(Product->A.Expression) &&
			                          Product->A.Expression->IsA<UMaterialExpressionTextureSample>();
			Sample = bSampleFirst ? &Product->A : &Product->B;
			Tint = bSampleFirst ? &Product->B : &Product->A;
			ConstantTint = bSampleFirst ? Product->ConstB : Product->ConstA;
		}
		if (!Graph.Current->Members.Remove(Sample->Expression))
		{
			return false;
		}
		const UTexture* Texture = SampleTexture(Material, *Sample);
		const auto* Parameter = Exact<UMaterialExpressionTextureSampleParameter2D>(Sample->Expression);
		const auto& Cache = Material.GetCachedExpressionData();
		if (!Texture || !HasAdditiveBindings(Cache, Parameter != nullptr) ||
		    (Parameter && !CaptureParameter(Cache, EMaterialParameterType::Texture, *Parameter, Out.TextureParameter)))
		{
			return false;
		}
		Out.TexturePath = Texture->GetPathName().ToLower();

		// A direct sample uses a unit tint. Both numeric roots share
		// the same indices so a common override keeps one binding.
		Out.Color = Tint ? Operand(*Tint, ConstantTint) : Scalar(ConstantTint);
		const float DefaultOpacity =
		    Opacity.UseConstant ? Opacity.Constant : FMaterialAttributeDefinitionMap::GetDefaultValue(MP_Opacity).X;
		Out.Opacity = Operand(Opacity, DefaultOpacity);
		return Out.Color != INDEX_NONE && Out.Opacity != INDEX_NONE;
	}

	bool CompileOpaque(const UMaterialEditorOnlyData& Data, FProgram& Out)
	{
		const bool bLit = Out.Kind == EKind::Lit;
		const auto& Color = bLit ? Data.BaseColor : Data.EmissiveColor;
		if ((Color.Expression && Color.UseConstant) || (Data.Roughness.Expression && Data.Roughness.UseConstant))
		{
			return false;
		}
		if (Color.Expression)
		{
			Out.Color = ExpressionIndex(Color, EPin::Color);
		}
		else
		{
			const FVector4f Default =
			    FMaterialAttributeDefinitionMap::GetDefaultValue(bLit ? MP_BaseColor : MP_EmissiveColor);
			Out.Color = Literal(EOperation::RGB,
			                    Color.UseConstant ? Color.Constant : FLinearColor(Default.X, Default.Y, Default.Z));
		}
		if (bLit)
		{
			if (Data.Roughness.Expression)
			{
				Out.Roughness = ExpressionIndex(Data.Roughness, EPin::Roughness);
			}
			else
			{
				Out.Roughness = Scalar(Data.Roughness.UseConstant
				                           ? Data.Roughness.Constant
				                           : FMaterialAttributeDefinitionMap::GetDefaultValue(MP_Roughness).X);
			}
		}
		return Out.Color != INDEX_NONE && (!bLit || Out.Roughness != INDEX_NONE);
	}

	bool CaptureNumericInputs(const FMaterialCachedExpressionData& Cache, FProgram& Program) const
	{
		const int32 Vectors = Cache.GetNumParameters(EMaterialParameterType::Vector);
		const int32 Scalars = Cache.GetNumParameters(EMaterialParameterType::Scalar);
		const bool bAdditive = Program.Kind == EKind::AdditiveTexture;
		if (Vectors + Scalars != Parameters.Num() ||
		    (!bAdditive && (Cache.GetNumParameters(EMaterialParameterType::Texture) != 0 ||
		                    !Cache.DuplicateParameterErrors.IsEmpty())))
		{
			return false;
		}

		const bool bMulti = UsesTint(Program.Kind) || bIndirect || Vectors > 1 || Scalars > 1 ||
		                    (Scalars && Program.Kind == EKind::UnlitColor);
		TSet<FName> Seen;
		if (bAdditive)
		{
			// An unnamed sample keeps the installed texture binding.
			Seen.Add(Program.TextureParameter.IsEmpty() ? FName(TEXT("LinearColor"))
			                                            : FName(*Program.TextureParameter));
		}
		int32 VectorCount = 0;
		for (const UMaterialExpression* Parameter : Parameters)
		{
			const FName Symbol = Parameter->GetParameterName();
			if (Seen.Contains(Symbol))
			{
				return false;
			}
			Seen.Add(Symbol);
			const int32 Node = ParameterIndices.FindChecked(Parameter);
			if (!Program.Nodes.IsValidIndex(Node))
			{
				return false;
			}
			const bool bVector = Program.Nodes[Node].Op == EOperation::RGBA;
			const auto Type = bVector ? EMaterialParameterType::Vector : EMaterialParameterType::Scalar;
			VectorCount += bVector ? 1 : 0;
			FString Name;
			if (!CaptureParameter(Cache, Type, *Parameter, Name))
			{
				return false;
			}
			if (bMulti)
			{
				// Parameters were collected in the graph's emission order.
				Program.NumericInputs.Add(FNumericInput{Node, MoveTemp(Name)});
			}
			else
			{
				(bVector ? Program.ColorParameter : Program.RoughnessParameter) = MoveTemp(Name);
			}
		}
		return VectorCount == Vectors;
	}

	// Width is needed at a function boundary even when the expression
	// will only be evaluated later on the player's device. Never choose a
	// feature or quality input on the author's machine.
	int32 Width(const FNode& Node) const
	{
		const auto Read = [&](int32 Index) { return Widths.IsValidIndex(Index) ? Widths[Index] : 0; };
		const int32 First = Read(Node.Inputs[0]);
		switch (Node.Op)
		{
		case EOperation::Scalar:
		case EOperation::Length:
		case EOperation::Dot:
			return 1;
		case EOperation::RGB:
			return 3;
		case EOperation::RGBA:
			return 4;
		case EOperation::Channels:
			return FPlatformMath::CountBits(uint32(Node.Channels));
		case EOperation::Append:
			return First + Read(Node.Inputs[1]);
		case EOperation::Quality:
		case EOperation::VirtualTexture:
		case EOperation::ShadingPath:
		case EOperation::Feature:
			for (const int32 Branch : Node.Inputs)
			{
				if (Branch != INDEX_NONE && Read(Branch) != First)
				{
					return 0;
				}
			}
			return First;
		default:
			return FMath::Max(First, Read(Node.Inputs[1]));
		}
	}

	int32 Append(const FNode& Node)
	{
		if (Nodes.Num() >= MaxNodes)
		{
			return INDEX_NONE;
		}
		Widths.Add(Width(Node));
		return Nodes.Add(Node);
	}

	int32 Literal(EOperation Op, const FLinearColor& Value)
	{
		FNode Node;
		Node.Op = Op;
		Node.Literal = Value;
		return Append(Node);
	}

	int32 Scalar(float Value)
	{
		return Literal(EOperation::Scalar, FLinearColor(Value, 0.0f, 0.0f));
	}

	int32 Operand(const FExpressionInput& Pin, float Default)
	{
		return Pin.Expression ? ExpressionIndex(Pin, EPin::Operand) : Scalar(Default);
	}

	int32 Channels(int32 Input, uint8 Mask)
	{
		if (Input == INDEX_NONE || !Mask)
		{
			return INDEX_NONE;
		}
		const TPair<int32, uint8> Key(Input, Mask);
		if (const int32* Existing = ChannelIndices.Find(Key))
		{
			return *Existing;
		}
		FNode Node;
		Node.Op = EOperation::Channels;
		Node.Inputs[0] = Input;
		Node.Channels = Mask;
		return ChannelIndices.Add(Key, Append(Node));
	}

	int32 Unary(EOperation Op, int32 Input)
	{
		FNode Node;
		Node.Op = Op;
		Node.Inputs[0] = Input;
		return Input == INDEX_NONE ? INDEX_NONE : Append(Node);
	}

	int32 Unary(const FExpressionInput& Pin, EOperation Op)
	{
		return Unary(Op, ExpressionIndex(Pin, EPin::Operand));
	}

	int32 Binary(EOperation Op, int32 A, int32 B)
	{
		FNode Node;
		Node.Op = Op;
		Node.Inputs[0] = A;
		Node.Inputs[1] = B;
		return A == INDEX_NONE || B == INDEX_NONE ? INDEX_NONE : Append(Node);
	}

	template <typename T> int32 Binary(const T& Expression, EOperation Op)
	{
		const int32 A = Operand(Expression.A, Expression.ConstA);
		const int32 B = Operand(Expression.B, Expression.ConstB);
		return Binary(Op, A, B);
	}

	int32 Binary(EOperation Op, const FExpressionInput& Left, const FExpressionInput& Right)
	{
		const int32 A = ExpressionIndex(Left, EPin::Operand);
		const int32 B = ExpressionIndex(Right, EPin::Operand);
		return Binary(Op, A, B);
	}

	// UE 5.6 treats sine with a nonpositive period as radians. Its
	// cosine compiler instead passes a code index with no stable value.
	int32 Periodic(EOperation Op, const FExpressionInput& Pin, float Period)
	{
		if (!FMath::IsFinite(Period))
		{
			return INDEX_NONE;
		}
		if (Period <= 0.0f)
		{
			return Op == EOperation::Sin ? Unary(Pin, Op) : INDEX_NONE;
		}
		const float Scale = 2.0f * static_cast<float>(UE_PI) / Period;
		if (!FMath::IsFinite(Scale))
		{
			return INDEX_NONE;
		}
		// Keep the multiply in the graph for instance overrides.
		const int32 Input = ExpressionIndex(Pin, EPin::Operand);
		return Unary(Op, Binary(EOperation::Multiply, Input, Scalar(Scale)));
	}

	int32 Clamp(const UMaterialExpressionClamp& Expression)
	{
		const auto Mode = Expression.ClampMode;
		if ((Mode != CMODE_Clamp && Mode != CMODE_ClampMin && Mode != CMODE_ClampMax) ||
		    (Mode == CMODE_ClampMin && Expression.Max.Expression) ||
		    (Mode == CMODE_ClampMax && Expression.Min.Expression))
		{
			return INDEX_NONE;
		}
		int32 Value = ExpressionIndex(Expression.Input, EPin::Operand);
		if (Mode != CMODE_ClampMax)
		{
			Value = Binary(EOperation::Max, Value, Operand(Expression.Min, Expression.MinDefault));
		}
		if (Mode != CMODE_ClampMin)
		{
			Value = Binary(EOperation::Min, Value, Operand(Expression.Max, Expression.MaxDefault));
		}
		return Value;
	}

	int32 Threshold(int32 Edge, int32 Value)
	{
		// HLSL step includes the edge itself.
		const int32 Below =
		    Unary(EOperation::Saturate, Unary(EOperation::Sign, Binary(EOperation::Subtract, Edge, Value)));
		return Binary(EOperation::Subtract, Scalar(1.0f), Below);
	}

	int32 Range(int32 Low, int32 High, int32 Value, bool bClamp)
	{
		const int32 Distance = Binary(EOperation::Subtract, Value, Low);
		const int32 Width = Binary(EOperation::Subtract, High, Low);
		const int32 Alpha = Binary(EOperation::Divide, Distance, Width);
		return bClamp ? Unary(EOperation::Saturate, Alpha) : Alpha;
	}

	// Some engine functions implement the scalar smoothstep intrinsic
	// as a Custom node. Recognize only a single call on three scalar pins.
	// The program never stores or executes the author's shader source.
	int32 Intrinsic(const UMaterialExpressionCustom& Expression)
	{
		if (!Graph.Current->Caller || Expression.OutputType != CMOT_Float1 || Expression.Inputs.Num() != 3 ||
		    !Expression.AdditionalOutputs.IsEmpty() || !Expression.AdditionalDefines.IsEmpty() ||
		    !Expression.IncludeFilePaths.IsEmpty() || Expression.Code.Len() > 1024)
		{
			return INDEX_NONE;
		}
		FString Body = Expression.Code.TrimStartAndEnd();
		if (!Body.RemoveFromStart(TEXT("return smoothstep("), ESearchCase::CaseSensitive) ||
		    !Body.RemoveFromEnd(TEXT(");"), ESearchCase::CaseSensitive))
		{
			return INDEX_NONE;
		}
		TArray<FString> Names;
		if (Body.ParseIntoArray(Names, TEXT(","), false) != 3)
		{
			return INDEX_NONE;
		}
		int32 Args[3];
		TSet<FName> Used;
		for (int32 I = 0; I < 3; ++I)
		{
			const FString Name = Names[I].TrimStartAndEnd();
			const auto* Input = Expression.Inputs.FindByPredicate(
			    [&](const FCustomInput& Candidate)
			    { return Candidate.InputName.ToString().Equals(Name, ESearchCase::CaseSensitive); });
			if (!Input || Input->InputName.IsNone() || Used.Contains(Input->InputName) || Name.IsEmpty() ||
			    FChar::IsDigit(Name[0]))
			{
				return INDEX_NONE;
			}
			for (const TCHAR C : Name)
			{
				if (!FChar::IsAlnum(C) && C != TEXT('_'))
				{
					return INDEX_NONE;
				}
			}
			Used.Add(Input->InputName);
			Args[I] = ExpressionIndex(Input->Input, EPin::Operand);
			if (!Widths.IsValidIndex(Args[I]) || Widths[Args[I]] != 1)
			{
				return INDEX_NONE;
			}
		}
		return SmoothCurve(Args[0], Args[1], Args[2]);
	}

	int32 Smooth(const UMaterialExpressionSmoothStep& Value)
	{
		const int32 Low = Operand(Value.Min, Value.ConstMin);
		const int32 Input = Operand(Value.Value, Value.ConstValue);
		if (!Value.Min.Expression && !Value.Max.Expression && Value.ConstMin == Value.ConstMax)
		{
			return Threshold(Low, Input);
		}
		const int32 High = Operand(Value.Max, Value.ConstMax);
		if (High == Low)
		{
			return Threshold(Low, Input);
		}
		return SmoothCurve(Low, High, Input);
	}

	int32 SmoothCurve(int32 Low, int32 High, int32 Input)
	{
		const int32 T = Range(Low, High, Input, true);
		const int32 Curve = Binary(EOperation::Subtract, Scalar(3.0f), Binary(EOperation::Multiply, Scalar(2.0f), T));
		return Binary(EOperation::Multiply, Binary(EOperation::Multiply, T, T), Curve);
	}

	int32 Grey(const UMaterialExpressionDesaturation& Value)
	{
		const int32 Input = ExpressionIndex(Value.Input, EPin::Operand);
		if (!Nodes.IsValidIndex(Input))
		{
			return INDEX_NONE;
		}
		// Replicate a scalar into all three channels. UE drops alpha
		// before applying the weights from the author's working space.
		const int32 Color = Nodes[Input].Op == EOperation::RGBA
		                        ? Channels(Input, 7)
		                        : Binary(EOperation::Add, Input, Literal(EOperation::RGB, FLinearColor::Black));
		const int32 Weights = Literal(EOperation::RGB, Value.LuminanceFactors);
		const int32 Luminance = Binary(EOperation::Dot, Color, Weights);
		if (!Value.Fraction.Expression)
		{
			return Luminance;
		}
		FNode Node;
		Node.Op = EOperation::Lerp;
		Node.Inputs[0] = Color;
		Node.Inputs[1] = Luminance;
		Node.Inputs[2] = ExpressionIndex(Value.Fraction, EPin::Operand);
		return Node.Inputs[2] == INDEX_NONE ? INDEX_NONE : Append(Node);
	}

	int32 Power(const UMaterialExpressionPower& Value)
	{
		float Exponent = Value.ConstExponent;
		if (Value.Exponent.Expression)
		{
			const auto* Pin = Trace(Value.Exponent);
			const auto* Constant = Pin ? Exact<UMaterialExpressionConstant>(Pin->Expression) : nullptr;
			if (!Constant || !FullOutput(*Pin))
			{
				return INDEX_NONE;
			}
			Consumed.Add(Constant);
			Exponent = Constant->R;
		}
		if (!FMath::IsFinite(Exponent) || Exponent < 0.0f || Exponent > 8.0f ||
		    Exponent * 2 != FMath::FloorToFloat(Exponent * 2))
		{
			return INDEX_NONE;
		}
		const int32 Base = ExpressionIndex(Value.Base, EPin::Operand);
		if (Exponent == 1.0f)
		{
			return Base;
		}
		if (Exponent == 0.0f)
		{
			const int32 Zero = Binary(EOperation::Multiply, Base, Scalar(0.0f));
			return Binary(EOperation::Add, Zero, Scalar(1.0f));
		}
		// Match the positive base cutoff in UE's PositiveClampedPow.
		const int32 Difference = Binary(EOperation::Subtract, Base, Scalar(2.980233e-8f));
		const int32 Gate = Unary(EOperation::Saturate, Unary(EOperation::Sign, Difference));
		const int32 Positive = Binary(EOperation::Max, Base, Scalar(0.0f));
		int32 Result = Gate;
		for (int32 I = 0; I < int32(Exponent); ++I)
		{
			Result = Binary(EOperation::Multiply, Result, Positive);
		}
		if (Exponent != float(int32(Exponent)))
		{
			Result = Binary(EOperation::Multiply, Result, Unary(EOperation::Sqrt, Positive));
		}
		return Result;
	}

	int32 Interpolate(const UMaterialExpressionLinearInterpolate& Expression)
	{
		FNode Node;
		Node.Op = EOperation::Lerp;
		Node.Inputs[0] = Operand(Expression.A, Expression.ConstA);
		Node.Inputs[1] = Operand(Expression.B, Expression.ConstB);
		Node.Inputs[2] = Operand(Expression.Alpha, Expression.ConstAlpha);
		return Node.Inputs[0] == INDEX_NONE || Node.Inputs[1] == INDEX_NONE || Node.Inputs[2] == INDEX_NONE
		           ? INDEX_NONE
		           : Append(Node);
	}

	int32 NumericSwitch(const FSwitchInputs& Switch)
	{
		FNode Node;
		Node.Op = Switch.Op;
		for (int32 I = 0; I < UE_ARRAY_COUNT(Switch.Pins); ++I)
		{
			const auto* Pin = Switch.Pins[I];
			if (Pin && Pin->Expression)
			{
				Node.Inputs[I] = ExpressionIndex(*Pin, EPin::Operand);
				if (Node.Inputs[I] == INDEX_NONE)
				{
					return INDEX_NONE;
				}
			}
		}
		return Append(Node);
	}

	int32 Emit(const UMaterialExpression* Expression)
	{
		if (const auto* Value = Exact<UMaterialExpressionConstant>(Expression))
		{
			return Scalar(Value->R);
		}
		if (const auto* Value = Exact<UMaterialExpressionConstant2Vector>(Expression))
		{
			const int32 X = Scalar(Value->R);
			return Binary(EOperation::Append, X, Scalar(Value->G));
		}
		if (const auto* Value = Exact<UMaterialExpressionConstant3Vector>(Expression))
		{
			return Literal(EOperation::RGB, Value->Constant);
		}
		if (const auto* Value = Exact<UMaterialExpressionConstant4Vector>(Expression))
		{
			return Literal(EOperation::RGBA, Value->Constant);
		}
		if (const auto* Value = Exact<UMaterialExpressionFunctionInput>(Expression))
		{
			return NumericArgument(*Value);
		}
		if (const auto* Value = Exact<UMaterialExpressionVectorParameter>(Expression))
		{
			const int32 Index = Literal(EOperation::RGBA, Value->DefaultValue);
			if (Index != INDEX_NONE)
			{
				Widths[Index] = 3;
			}
			return Index;
		}
		if (const auto* Value = Exact<UMaterialExpressionScalarParameter>(Expression))
		{
			return Scalar(Value->DefaultValue);
		}
		if (const auto* Value = Exact<UMaterialExpressionAdd>(Expression))
		{
			return Binary(*Value, EOperation::Add);
		}
		if (const auto* Value = Exact<UMaterialExpressionSubtract>(Expression))
		{
			return Binary(*Value, EOperation::Subtract);
		}
		if (const auto* Value = Exact<UMaterialExpressionMultiply>(Expression))
		{
			return Binary(*Value, EOperation::Multiply);
		}
		if (const auto* Value = Exact<UMaterialExpressionDivide>(Expression))
		{
			return Binary(*Value, EOperation::Divide);
		}
		if (const auto* Value = Exact<UMaterialExpressionFmod>(Expression))
		{
			return Binary(EOperation::Fmod, Value->A, Value->B);
		}
		if (const auto* Value = Exact<UMaterialExpressionComponentMask>(Expression))
		{
			// UE applies the source pin before this second mask. A vector
			// parameter's first pin has already discarded its alpha.
			const int32 Source = ExpressionIndex(Value->Input, EPin::Operand);
			if (Source == INDEX_NONE || (Value->A && Value->Input.OutputIndex == 0 &&
			                             Exact<UMaterialExpressionVectorParameter>(Value->Input.Expression)))
			{
				return INDEX_NONE;
			}
			return Channels(Source, ChannelBits(Value->R, Value->G, Value->B, Value->A));
		}
		if (const auto* Value = Exact<UMaterialExpressionAppendVector>(Expression))
		{
			return Binary(EOperation::Append, Value->A, Value->B);
		}
		if (const auto* Value = Exact<UMaterialExpressionMin>(Expression))
		{
			return Binary(*Value, EOperation::Min);
		}
		if (const auto* Value = Exact<UMaterialExpressionMax>(Expression))
		{
			return Binary(*Value, EOperation::Max);
		}
		if (const auto* Value = Exact<UMaterialExpressionClamp>(Expression))
		{
			return Clamp(*Value);
		}
		if (const auto* Value = Exact<UMaterialExpressionOneMinus>(Expression))
		{
			const int32 One = Scalar(1.0f);
			return Binary(EOperation::Subtract, One, ExpressionIndex(Value->Input, EPin::Operand));
		}
		if (const auto* Value = Exact<UMaterialExpressionAbs>(Expression))
		{
			return Unary(Value->Input, EOperation::Abs);
		}
		if (const auto* Value = Exact<UMaterialExpressionSaturate>(Expression))
		{
			return Unary(Value->Input, EOperation::Saturate);
		}
		if (const auto* Value = Exact<UMaterialExpressionFloor>(Expression))
		{
			return Unary(Value->Input, EOperation::Floor);
		}
		if (const auto* Value = Exact<UMaterialExpressionCeil>(Expression))
		{
			return Unary(Value->Input, EOperation::Ceil);
		}
		if (const auto* Value = Exact<UMaterialExpressionFrac>(Expression))
		{
			return Unary(Value->Input, EOperation::Frac);
		}
		if (const auto* Value = Exact<UMaterialExpressionSign>(Expression))
		{
			return Unary(Value->Input, EOperation::Sign);
		}
		if (const auto* Value = Exact<UMaterialExpressionSquareRoot>(Expression))
		{
			return Unary(Value->Input, EOperation::Sqrt);
		}
		if (const auto* Value = Exact<UMaterialExpressionSine>(Expression))
		{
			return Periodic(EOperation::Sin, Value->Input, Value->Period);
		}
		if (const auto* Value = Exact<UMaterialExpressionCosine>(Expression))
		{
			return Periodic(EOperation::Cos, Value->Input, Value->Period);
		}
		if (const auto* Value = Exact<UMaterialExpressionArctangent>(Expression))
		{
			return Unary(Value->Input, EOperation::Atan);
		}
		if (const auto* Value = Exact<UMaterialExpressionLength>(Expression))
		{
			return Unary(Value->Input, EOperation::Length);
		}
		if (const auto* Value = Exact<UMaterialExpressionDistance>(Expression))
		{
			return Unary(EOperation::Length, Binary(EOperation::Subtract, Value->A, Value->B));
		}
		if (const auto* Value = Exact<UMaterialExpressionNormalize>(Expression))
		{
			return Unary(Value->VectorInput, EOperation::Normalize);
		}
		if (const auto* Value = Exact<UMaterialExpressionCrossProduct>(Expression))
		{
			return Binary(EOperation::Cross, Value->A, Value->B);
		}
		if (const auto* Value = Exact<UMaterialExpressionDotProduct>(Expression))
		{
			return Binary(EOperation::Dot, Value->A, Value->B);
		}
		if (const auto* Value = Exact<UMaterialExpressionLinearInterpolate>(Expression))
		{
			return Interpolate(*Value);
		}
		FSwitchInputs Switch;
		if (Switch.Read(Expression))
		{
			return NumericSwitch(Switch);
		}
		// Several expression classes do not export StaticClass in UE 5.6.
		const FString ClassPath = Expression->GetClass()->GetPathName();
		if (ClassPath == TEXT("/Script/Engine.MaterialExpressionConstantBiasScale"))
		{
			const auto& V = *static_cast<const UMaterialExpressionConstantBiasScale*>(Expression);
			const int32 Input = ExpressionIndex(V.Input, EPin::Operand);
			const int32 Offset = Binary(EOperation::Add, Scalar(V.Bias), Input);
			return Binary(EOperation::Multiply, Offset, Scalar(V.Scale));
		}
		if (ClassPath == TEXT("/Script/Engine.MaterialExpressionDesaturation"))
		{
			return Grey(*static_cast<const UMaterialExpressionDesaturation*>(Expression));
		}
		if (ClassPath == TEXT("/Script/Engine.MaterialExpressionCustom"))
		{
			return Intrinsic(*static_cast<const UMaterialExpressionCustom*>(Expression));
		}
		if (ClassPath == TEXT("/Script/Engine.MaterialExpressionSmoothStep"))
		{
			return Smooth(*static_cast<const UMaterialExpressionSmoothStep*>(Expression));
		}
		if (ClassPath == TEXT("/Script/Engine.MaterialExpressionStep"))
		{
			const auto& V = *static_cast<const UMaterialExpressionStep*>(Expression);
			const int32 Edge = Operand(V.Y, V.ConstY);
			const int32 Input = Operand(V.X, V.ConstX);
			return Threshold(Edge, Input);
		}
		if (ClassPath == TEXT("/Script/Engine.MaterialExpressionInverseLinearInterpolate"))
		{
			const auto& V = *static_cast<const UMaterialExpressionInverseLinearInterpolate*>(Expression);
			const int32 Low = Operand(V.A, V.ConstA);
			const int32 High = Operand(V.B, V.ConstB);
			const int32 Input = Operand(V.Value, V.ConstValue);
			return Range(Low, High, Input, V.bClampResult);
		}
		if (ClassPath == TEXT("/Script/Engine.MaterialExpressionPower"))
		{
			return Power(*static_cast<const UMaterialExpressionPower*>(Expression));
		}
		if (ClassPath == TEXT("/Script/Engine.MaterialExpressionRound"))
		{
			const auto* Value = static_cast<const UMaterialExpressionRound*>(Expression);
			return Unary(Value->Input, EOperation::Round);
		}
		if (ClassPath == TEXT("/Script/Engine.MaterialExpressionTruncate"))
		{
			const auto* Value = static_cast<const UMaterialExpressionTruncate*>(Expression);
			return Unary(Value->Input, EOperation::Trunc);
		}
		return INDEX_NONE;
	}

	int32 ExpressionIndex(const FExpressionInput& InputPin, EPin Role)
	{
		TGuardValue<FInvocation*> Scope(Graph.Current, Graph.Current);
		const FExpressionInput* Source = Resolve(InputPin);
		if (!Source)
		{
			return INDEX_NONE;
		}
		const FExpressionInput& Pin = *Source;
		uint8 Mask = 0;
		if (!Graph.Current->Members.Contains(Pin.Expression) || Depth >= 64 || !NumericOutput(Pin, Mask))
		{
			return INDEX_NONE;
		}
		// Cache the expression before projecting any of its output pins.
		const int32 Input = ExpressionNode(Pin.Expression, Role);
		return Mask ? Channels(Input, Mask) : Input;
	}

	int32 ExpressionNode(const UMaterialExpression* Expression, EPin Role)
	{
		// Classify every edge, including references to a previously
		// emitted leaf that is also connected directly to an output.
		const auto* Vector = Exact<UMaterialExpressionVectorParameter>(Expression);
		const auto* ScalarValue = Exact<UMaterialExpressionScalarParameter>(Expression);
		bIndirect |= (Vector && Role != EPin::Color) || (ScalarValue && Role != EPin::Roughness);
		auto& Indices = (Vector || ScalarValue) ? ParameterIndices : Graph.Current->Indices;
		if (const int32* Existing = Indices.Find(Expression))
		{
			// An unfinished expression denotes a cycle.
			return *Existing;
		}
		if (Vector || ScalarValue)
		{
			if ((Vector && Vector->bUseCustomPrimitiveData) || (ScalarValue && ScalarValue->bUseCustomPrimitiveData))
			{
				return INDEX_NONE;
			}
			// Copies of a parameter in different branches share one global
			// override. Only coalesce leaves with identical type and value.
			const FName Name = Expression->GetParameterName();
			if (const auto* First = Parameters.FindByPredicate([Name](const UMaterialExpression* Other)
			                                                   { return Other->GetParameterName() == Name; }))
			{
				if ((*First)->GetClass() != Expression->GetClass())
				{
					return INDEX_NONE;
				}
				const int32* Previous = Indices.Find(*First);
				const FLinearColor Default =
				    Vector ? Vector->DefaultValue : FLinearColor(ScalarValue->DefaultValue, 0.0f, 0.0f);
				if (!Previous || !Nodes.IsValidIndex(*Previous) || Nodes[*Previous].Literal != Default)
				{
					return INDEX_NONE;
				}
				const int32 Shared = *Previous;
				Indices.Add(Expression, Shared);
				return Shared;
			}
			if (Parameters.Num() >= MaxNumericInputs)
			{
				return INDEX_NONE;
			}
			Parameters.Add(Expression);
		}
		TGuardValue<int32> Guard(Depth, Depth + 1);
		Indices.Add(Expression, INDEX_NONE);
		const int32 Result = Emit(Expression);
		Indices.FindChecked(Expression) = Result;
		return Result;
	}

	TArray<const UMaterialExpression*, TInlineAllocator<4>> Parameters;
	bool bIndirect = false;
	TArray<FTextureAlternative> Samples;
	TSet<uint16> MaskSamples;
	int32 ZeroTime = INDEX_NONE;
	FUVRoots UVDefaults;
	uint16 SamplerMask = 0;
	int32 TextureParameters = 0;
	TSet<const UObject*> Overridden;
	int32 Depth = 0;
	int32 FactorBudget = MaxExpressionSteps;
	TSet<const UMaterialExpression*> Consumed;
	FFunctionGraph Graph;
	TMap<const UMaterialExpression*, int32> ParameterIndices;
	TArray<int32> Widths;
	TMap<TPair<int32, uint8>, int32> ChannelIndices;
	TArray<FNode> Nodes;
};
} // namespace SurfaceCompilation

static bool CompileEngineSurface(UMaterial& Material, ModContent::FResourceSlot& Slot, FString& Error)
{
	using namespace SurfaceCompilation;
	const bool bUnlit = Material.GetShadingModels().GetShadingModelField() == (1u << MSM_Unlit);
	const bool bAdditive = Material.BlendMode == BLEND_Additive;
	if (!IsSurface(Material, bUnlit, bAdditive))
	{
		Error = TEXT("Expected a single-sided opaque surface or a two-sided unlit additive surface before DOF.");
		return false;
	}

	FProgram Program;
	const TCHAR* Path = TemplatePath;
	if (bAdditive)
	{
		Path = AdditiveTemplatePath;
		if (!CaptureAdditive(Material, Program))
		{
			// Discard any partial direct bindings before compiling the graph.
			Program = FProgram{};
			Program.Kind = EKind::AdditiveTexture;
			if (!FCompiler().Compile(Material, Program))
			{
				Error = TEXT("Expected one UV0 sRGB Texture2D sample with optional numeric tint and scalar opacity.");
				return false;
			}
		}
	}
	else if (!Material.GetReferencedTextures().IsEmpty())
	{
		const UTexture* Texture = bUnlit ? DirectTexture(Material, false) : nullptr;
		if (!Texture)
		{
			Error =
			    TEXT("Expected one direct RGB sample of a persistent sRGB Texture2D using UV0 and the asset sampler.");
			return false;
		}
		Path = TextureTemplatePath;
		Program.Kind = EKind::UnlitTexture;
		Program.TexturePath = Texture->GetPathName().ToLower();
		if (!CaptureTextureParameter(Material, Program))
		{
			Error = TEXT("The surface texture disagrees with the material's cached global bindings.");
			return false;
		}
	}
	else
	{
		if (bUnlit)
		{
			Path = ColorTemplatePath;
			Program.Kind = EKind::UnlitColor;
		}
		const auto& Cache = Material.GetCachedExpressionData();
		const int32 Inputs = Cache.GetNumParameters(EMaterialParameterType::Vector) +
		                     Cache.GetNumParameters(EMaterialParameterType::Scalar);
		if (Inputs > MaxNumericInputs)
		{
			Error =
			    FString::Printf(TEXT("The surface has %d numeric parameters. The material protocol supports up to %d."),
			                    Inputs, MaxNumericInputs);
			return false;
		}
		if (!FCompiler().Compile(Material, Program))
		{
			Error = TEXT("Unsupported surface expression, component mask, parameter binding or graph topology.");
			return false;
		}
	}

	auto* Template = LoadObject<UMaterial>(nullptr, Path);
	if (!IsValid(Template) || Template->GetClass() != UMaterial::StaticClass() || Template->GetPathName() != Path ||
	    !ModContent::MaterialIR::IsTemplate(*Template) || !IsSurface(*Template, bUnlit, bAdditive) ||
	    !IsTemplateGraph(*Template, Program.Kind) || !CompatibleSettings(Material, *Template) ||
	    !ModContent::MaterialIR::EncodeProgram(*Template, Program.Template))
	{
		Error = TEXT("The installed surface shader does not support this material's bindings or rendering settings.");
		return false;
	}
	return ModContent::SurfaceIR::Encode(Program, Slot, Error);
}
bool CompileSurface(UMaterial& Material, FCompiledMaterial& Compiled, FString& Error)
{
	if (Material.BlendMode == BLEND_Masked || Material.BlendMode == BLEND_Opaque)
	{
		if (!ModContent::SurfaceIR::ValidMaskClip(Material.OpacityMaskClipValue))
		{
			Error = TEXT("Opacity Mask Clip Value must be a finite number from 0 to 1.");
			return false;
		}
		if (Material.bUseAlphaToCoverage && Material.MaterialDomain != MD_Surface)
		{
			Error = TEXT("Alpha to Coverage requires a masked surface material.");
			return false;
		}
	}
	// Select a paired recipe whenever possible. The base may be exported
	// before its instances, so it must make the same choice independently.
	ModContent::SurfaceIR::FProgram Program;
	Program.Kind = ModContent::SurfaceIR::EKind::AdditiveTexture;
	SurfaceCompilation::FCompiler Compiler;
	FString RecipeError;
	if (Compiler.Compile(Material, Program, true) && Compiler.BindTextures(Material, Program, Compiled) &&
	    ModContent::SurfaceIR::Encode(Program, Compiled.Slot, RecipeError))
	{
		return true;
	}
	Compiled.Layout = {};
	FString EngineError;
	const bool bFunctions = !Material.GetCachedExpressionData().FunctionInfos.IsEmpty();
	if (!bFunctions && CompileEngineSurface(Material, Compiled.Slot, EngineError))
	{
		return true;
	}
	if (!RecipeError.IsEmpty())
	{
		Error = MoveTemp(RecipeError);
		return false;
	}
	if (Material.IsEditorOnlyDataValid() && Material.GetEditorOnlyData()->WorldPositionOffset.Expression)
	{
		Error = TEXT("Portable vertex offsets require a SpeedTree node on an opaque or masked textured static mesh. "
		             "Use constants, scalar parameters or target switches for modes, a billboard threshold from 0 to 1 "
		             "and a uniform Extra Bend WS input.");
		return false;
	}
	Error = bFunctions ? TEXT("Cannot expand this material function into a supported surface. Check the function "
	                          "inputs, outputs and shader operations.")
	                   : EngineError + TEXT(" No matching texture, mask, particle or UI shader recipe.");
	return false;
}
} // namespace Mod::Editor
