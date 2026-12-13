// Copyright (c) 2026 Nelaric Contributors
/** @file ModSurfaceCompiler.cpp
 * @brief Compiles lit and emissive inputs without choosing a target RHI.
 */
#include "ModSurfaceCompiler.h"

#include "Material/ModMaterialProgram.h"
#include "Material/ModSurfaceProgram.h"

#include "Engine/EngineTypes.h"
#include "Engine/Texture2D.h"
#include "MaterialCachedData.h"
#include "MaterialDomain.h"
#include "Materials/MaterialAttributeDefinitionMap.h"
#include "Materials/MaterialExpressionAdd.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Materials/MaterialExpressionConstant4Vector.h"
#include "Materials/MaterialExpressionDivide.h"
#include "Materials/MaterialExpressionFeatureLevelSwitch.h"
#include "Materials/MaterialExpressionLinearInterpolate.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionQualitySwitch.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionSubtract.h"
#include "Materials/MaterialExpressionTextureSample.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

namespace Mod::Editor
{
namespace SurfaceCompilation
{
using namespace ModContent::SurfaceIR;

// This is the complete set of other material inputs in UE 5.6.
// A hidden connection or a constant override still affects compilation.
bool OnlySurfaceInputs(const UMaterialEditorOnlyData& Data, bool bUnlit, bool bAdditive)
{
	const auto Empty = [](const auto& Pin) { return !Pin.Expression && !Pin.UseConstant; };
	if (bUnlit ? (!Empty(Data.BaseColor) || !Empty(Data.Roughness)) : !Empty(Data.EmissiveColor))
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
	return !Data.MaterialAttributes.Expression && Empty(Data.Metallic) && Empty(Data.Specular) &&
	       Empty(Data.Anisotropy) && Empty(Data.Normal) && Empty(Data.Tangent) && (bAdditive || Empty(Data.Opacity)) &&
	       Empty(Data.OpacityMask) && Empty(Data.WorldPositionOffset) && Empty(Data.Displacement) &&
	       Empty(Data.SubsurfaceColor) && Empty(Data.ClearCoat) && Empty(Data.ClearCoatRoughness) &&
	       Empty(Data.AmbientOcclusion) && Empty(Data.Refraction) && Empty(Data.PixelDepthOffset) &&
	       Empty(Data.ShadingModelFromMaterialExpression) && Empty(Data.SurfaceThickness) && Empty(Data.FrontMaterial);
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

/// Translucent shaders can write depth, velocity and fog even with only emissive and opacity connected.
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

bool CompatibleSettings(const UMaterial& Source, const UMaterial& Template)
{
	// A host may carry extra vertex factories. Never assume that a
	// requested one is supported just because the pixel inputs match.
	for (int32 I = 0; I < MATUSAGE_MAX; ++I)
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
	       Source.bUseAlphaToCoverage == Template.bUseAlphaToCoverage &&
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

// The installed texture shader samples referenced texture zero. Keep
// that object in the normal material cache so package relocation handles
// it exactly like any other hard reference.
const UTexture* SampleTexture(const UMaterial& Material, const FExpressionInput& Pin)
{
	const auto References = Material.GetReferencedTextures();
	if (!IsValid(Pin.Expression) || !FullOutput(Pin) || References.Num() != 1)
	{
		return nullptr;
	}

	const UMaterialExpressionTextureSample* Sample = Exact<UMaterialExpressionTextureSampleParameter2D>(Pin.Expression);
	if (!Sample)
	{
		Sample = Exact<UMaterialExpressionTextureSample>(Pin.Expression);
	}
	if (!Sample || Sample->Coordinates.Expression || Sample->TextureObject.Expression || Sample->MipValue.Expression ||
	    Sample->CoordinatesDX.Expression || Sample->CoordinatesDY.Expression ||
	    Sample->AutomaticViewMipBiasValue.Expression || Sample->ConstCoordinate != 0 ||
	    Sample->SamplerType != SAMPLERTYPE_Color || Sample->SamplerSource != SSM_FromTextureAsset ||
	    Sample->MipValueMode != TMVM_None || Sample->GatherMode != TGM_None || !Sample->AutomaticViewMipBias)
	{
		return nullptr;
	}

	const UTexture* Texture = Sample->Texture.Get();
	if (!IsValid(Texture) || Texture->GetClass() != UTexture2D::StaticClass() || References[0].Get() != Texture ||
	    !Texture->SRGB || Texture->VirtualTextureStreaming || Texture->Availability != ETextureAvailability::GPU ||
	    UMaterialExpressionTextureBase::GetSamplerTypeForTexture(Texture) != SAMPLERTYPE_Color || !Texture->IsAsset() ||
	    !Texture->HasAnyFlags(RF_Public) ||
	    Texture->HasAnyFlags(RF_Transient | RF_ClassDefaultObject | RF_NeedLoad | RF_NeedPostLoad) ||
	    Texture->GetOutermost()->HasAnyPackageFlags(PKG_EditorOnly | PKG_UncookedOnly | PKG_ContainsMap))
	{
		return nullptr;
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

/// Both the selected output and the input mask must identify the tint's alpha channel.
bool IsTintAlpha(const FExpressionInput& Pin, const UMaterialExpressionVectorParameter& Tint)
{
	if (Pin.Expression != &Tint || Pin.Mask != 1 || Pin.MaskR || Pin.MaskG || Pin.MaskB || Pin.MaskA != 1)
	{
		return false;
	}
	const FExpressionOutput* Output = Pin.Expression->GetOutput(Pin.OutputIndex);
	return Output && Output->Mask == 1 && !Output->MaskR && !Output->MaskG && !Output->MaskB && Output->MaskA == 1;
}

/// Reject unused bindings and dependencies before reading a global default from the expression cache.
bool HasAdditiveBindings(const FMaterialCachedExpressionData& Cache, bool bVector, bool bTexture)
{
	if (!Cache.EditorOnlyData || Cache.bHasMaterialLayers || !Cache.FunctionInfos.IsEmpty() ||
	    !Cache.ParameterCollectionInfos.IsEmpty() || !Cache.ReferencedExternalCodeExpressionClasses.IsEmpty() ||
	    !Cache.DuplicateParameterErrors.IsEmpty())
	{
		return false;
	}
	for (int32 I = 0; I < NumMaterialParameterTypes; ++I)
	{
		const auto Type = static_cast<EMaterialParameterType>(I);
		const bool bExpected = (Type == EMaterialParameterType::Vector && bVector) ||
		                       (Type == EMaterialParameterType::Texture && bTexture);
		if (Cache.GetNumParameters(Type) != (bExpected ? 1 : 0))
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
	if (!HasAdditiveBindings(Cache, Vector != nullptr, TextureParameter != nullptr) ||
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

enum class EPin
{
	Operand,
	Color,
	Roughness
};

class FCompiler
{
public:
	bool Compile(const UMaterial& Material, FProgram& Out)
	{
		if (Material.GetExpressions().Num() > MaxNodes)
		{
			return false;
		}
		for (const UMaterialExpression* Expression : Material.GetExpressions())
		{
			if (!IsValid(Expression) || Expressions.Contains(Expression))
			{
				return false;
			}
			Expressions.Add(Expression);
		}

		const auto& Data = *Material.GetEditorOnlyData();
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
		// Unvisited expressions may represent custom outputs outside the
		// regular input list. This compiler cannot discard them.
		if (Out.Color == INDEX_NONE || (bLit && Out.Roughness == INDEX_NONE) || Indices.Num() != Expressions.Num())
		{
			return false;
		}
		Out.Nodes = MoveTemp(Nodes);
		return CaptureNumericInputs(Material.GetCachedExpressionData(), Out);
	}

private:
	bool CaptureNumericInputs(const FMaterialCachedExpressionData& Cache, FProgram& Program) const
	{
		const int32 Vectors = Cache.GetNumParameters(EMaterialParameterType::Vector);
		const int32 Scalars = Cache.GetNumParameters(EMaterialParameterType::Scalar);
		if (Cache.GetNumParameters(EMaterialParameterType::Texture) != 0 || Vectors + Scalars != Parameters.Num())
		{
			return false;
		}

		const bool bMulti = Vectors > 1 || Scalars > 1 || (Scalars && Program.Kind == EKind::UnlitColor);
		TSet<FName> Seen;
		int32 VectorCount = 0;
		for (const UMaterialExpression* Parameter : Parameters)
		{
			const FName Symbol = Parameter->GetParameterName();
			if (Seen.Contains(Symbol))
			{
				return false;
			}
			Seen.Add(Symbol);
			const int32 Node = Indices.FindChecked(Parameter);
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
				FString& LegacyName = bVector ? Program.ColorParameter : Program.RoughnessParameter;
				LegacyName = MoveTemp(Name);
				if (bIndirect)
				{
					int32& Input = bVector ? Program.VectorInput : Program.ScalarInput;
					Input = Node;
				}
			}
		}
		return VectorCount == Vectors;
	}

	int32 Append(const FNode& Node)
	{
		return Nodes.Num() < MaxNodes ? Nodes.Add(Node) : INDEX_NONE;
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

	template <typename T> int32 Binary(const T& Expression, EOperation Op)
	{
		FNode Node;
		Node.Op = Op;
		Node.Inputs[0] = Operand(Expression.A, Expression.ConstA);
		Node.Inputs[1] = Operand(Expression.B, Expression.ConstB);
		return Node.Inputs[0] == INDEX_NONE || Node.Inputs[1] == INDEX_NONE ? INDEX_NONE : Append(Node);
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

	bool Branch(const FExpressionInput& Pin, int32& Out)
	{
		if (!Pin.Expression)
		{
			Out = INDEX_NONE;
			return true;
		}
		Out = ExpressionIndex(Pin, EPin::Operand);
		return Out != INDEX_NONE;
	}

	int32 FeatureSwitch(const UMaterialExpressionFeatureLevelSwitch& Expression)
	{
		FNode Node;
		Node.Op = EOperation::Feature;
		Node.Inputs[0] = ExpressionIndex(Expression.Default, EPin::Operand);
		for (int32 I = 0; I < ERHIFeatureLevel::Num; ++I)
		{
			if (I != ERHIFeatureLevel::ES3_1 && I != ERHIFeatureLevel::SM5 && I != ERHIFeatureLevel::SM6 &&
			    Expression.Inputs[I].Expression)
			{
				return INDEX_NONE;
			}
		}
		if (Node.Inputs[0] == INDEX_NONE || !Branch(Expression.Inputs[ERHIFeatureLevel::ES3_1], Node.Inputs[1]) ||
		    !Branch(Expression.Inputs[ERHIFeatureLevel::SM5], Node.Inputs[2]) ||
		    !Branch(Expression.Inputs[ERHIFeatureLevel::SM6], Node.Inputs[3]))
		{
			return INDEX_NONE;
		}
		return Append(Node);
	}

	int32 QualitySwitch(const UMaterialExpressionQualitySwitch& Expression)
	{
		static_assert(EMaterialQualityLevel::Num == 4);
		FNode Node;
		Node.Op = EOperation::Quality;
		Node.Inputs[0] = ExpressionIndex(Expression.Default, EPin::Operand);
		for (int32 I = 0; I < EMaterialQualityLevel::Num; ++I)
		{
			if (!Branch(Expression.Inputs[I], Node.Inputs[I + 1]))
			{
				return INDEX_NONE;
			}
		}
		return Node.Inputs[0] == INDEX_NONE ? INDEX_NONE : Append(Node);
	}

	int32 Emit(const UMaterialExpression* Expression)
	{
		if (const auto* Value = Exact<UMaterialExpressionConstant>(Expression))
		{
			return Scalar(Value->R);
		}
		if (const auto* Value = Exact<UMaterialExpressionConstant3Vector>(Expression))
		{
			return Literal(EOperation::RGB, Value->Constant);
		}
		if (const auto* Value = Exact<UMaterialExpressionConstant4Vector>(Expression))
		{
			return Literal(EOperation::RGBA, Value->Constant);
		}
		if (const auto* Value = Exact<UMaterialExpressionVectorParameter>(Expression))
		{
			return Literal(EOperation::RGBA, Value->DefaultValue);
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
		if (const auto* Value = Exact<UMaterialExpressionLinearInterpolate>(Expression))
		{
			return Interpolate(*Value);
		}
		if (const auto* Value = Exact<UMaterialExpressionFeatureLevelSwitch>(Expression))
		{
			return FeatureSwitch(*Value);
		}
		if (const auto* Value = Exact<UMaterialExpressionQualitySwitch>(Expression))
		{
			return QualitySwitch(*Value);
		}
		return INDEX_NONE;
	}

	int32 ExpressionIndex(const FExpressionInput& Pin, EPin Role)
	{
		const UMaterialExpression* Expression = Pin.Expression;
		if (!Expressions.Contains(Expression) || !FullOutput(Pin) || Depth >= 64)
		{
			return INDEX_NONE;
		}
		// Classify every edge, including references to a previously
		// emitted leaf that is also connected directly to an output.
		const auto* Vector = Exact<UMaterialExpressionVectorParameter>(Expression);
		const auto* ScalarValue = Exact<UMaterialExpressionScalarParameter>(Expression);
		bIndirect |= (Vector && Role != EPin::Color) || (ScalarValue && Role != EPin::Roughness);
		if (const int32* Existing = Indices.Find(Expression))
		{
			// An unfinished expression denotes a cycle.
			return *Existing;
		}
		if (Vector || ScalarValue)
		{
			if (Parameters.Num() >= MaxNumericInputs || (Vector && Vector->bUseCustomPrimitiveData) ||
			    (ScalarValue && ScalarValue->bUseCustomPrimitiveData))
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
	int32 Depth = 0;
	TSet<const UMaterialExpression*> Expressions;
	TMap<const UMaterialExpression*, int32> Indices;
	TArray<FNode> Nodes;
};
} // namespace SurfaceCompilation

bool CompileSurface(UMaterial& Material, ModContent::FResourceSlot& Slot, FString& Error)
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
			Error = TEXT("Expected a UV0 sRGB Texture2D multiplied by a constant RGB tint and constant opacity, ")
			    TEXT("or by a global vector with its alpha connected to opacity.");
			return false;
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
} // namespace Mod::Editor
