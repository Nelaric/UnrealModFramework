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
bool OnlySurfaceInputs(const UMaterialEditorOnlyData& Data, bool bUnlit)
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
	       Empty(Data.Anisotropy) && Empty(Data.Normal) && Empty(Data.Tangent) && Empty(Data.Opacity) &&
	       Empty(Data.OpacityMask) && Empty(Data.WorldPositionOffset) && Empty(Data.Displacement) &&
	       Empty(Data.SubsurfaceColor) && Empty(Data.ClearCoat) && Empty(Data.ClearCoatRoughness) &&
	       Empty(Data.AmbientOcclusion) && Empty(Data.Refraction) && Empty(Data.PixelDepthOffset) &&
	       Empty(Data.ShadingModelFromMaterialExpression) && Empty(Data.SurfaceThickness) && Empty(Data.FrontMaterial);
}

bool IsSurface(const UMaterial& Material, bool bUnlit)
{
	const EMaterialShadingModel Shading = bUnlit ? MSM_Unlit : MSM_DefaultLit;
	return Material.MaterialDomain == MD_Surface && Material.BlendMode == BLEND_Opaque &&
	       Material.GetBlendMode() == BLEND_Opaque && !Material.IsTwoSided() &&
	       Material.GetShadingModels().GetShadingModelField() == (1u << Shading) &&
	       !Material.IsShadingModelFromMaterialExpression() && !Material.bUseMaterialAttributes &&
	       !Material.bEnableExecWire && !Material.bUsedAsSpecialEngineMaterial && !Material.bIsSky &&
	       !Material.Wireframe && !Material.bFullyRough && !Material.bEnableTessellation && !Material.bIsThinSurface &&
	       !Material.DitheredLODTransition && !Material.DitherOpacityMask && !Material.bHasPixelAnimation &&
	       !Material.bDisableDepthTest && !Material.bCastDynamicShadowAsMasked && !Material.bEnableDisplacementFade &&
	       !Material.NumCustomizedUVs && Material.IsEditorOnlyDataValid() &&
	       Material.GetReferencedTextureCollections().IsEmpty() &&
	       OnlySurfaceInputs(*Material.GetEditorOnlyData(), bUnlit);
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
	return Source.MaterialDecalResponse == Template.MaterialDecalResponse &&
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
const UTexture* DirectTexture(const UMaterial& Material, bool bTemplate)
{
	const auto& Pin = Material.GetEditorOnlyData()->EmissiveColor;
	const auto Expressions = Material.GetExpressions();
	const auto References = Material.GetReferencedTextures();
	if (Pin.UseConstant || !FullOutput(Pin) || Expressions.Num() != 1 || Expressions[0].Get() != Pin.Expression ||
	    !IsValid(Pin.Expression) || References.Num() != 1)
	{
		return nullptr;
	}

	const auto* Parameter = Exact<UMaterialExpressionTextureSampleParameter2D>(Pin.Expression);
	const UMaterialExpressionTextureSample* Sample = Parameter;
	if (Parameter)
	{
		if (bTemplate && Parameter->ParameterName != TEXT("Texture"))
		{
			return nullptr;
		}
	}
	else if (!bTemplate)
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

bool IsTemplateGraph(const UMaterial& Template, EKind Kind)
{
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

// Instance overrides address global parameters by type and FName.
// The source expression and the serialized material cache must describe
// the same single binding before the shader writer can project its name.
bool CaptureParameter(const FMaterialCachedExpressionData& Cache, EMaterialParameterType Type,
                      const UMaterialExpression* Parameter, FString& Name)
{
	const int32 Count = Cache.GetNumParameters(Type);
	if (!Parameter)
	{
		return Count == 0;
	}
	const FName Symbol = Parameter->GetParameterName();
	if (Count != 1 || Symbol.IsNone() || Symbol == TEXT("SelectionColor"))
	{
		return false;
	}

	FMaterialParameterMetadata Authored;
	FMaterialParameterMetadata Cached;
	if (!Parameter->GetParameterValue(Authored) ||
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

bool CaptureParameters(const UMaterial& Material, FProgram& Program,
                       const UMaterialExpressionVectorParameter* VectorInput,
                       const UMaterialExpressionScalarParameter* ScalarInput)
{
	const auto& Cache = Material.GetCachedExpressionData();
	const auto& Inputs = *Material.GetEditorOnlyData();
	return CaptureParameter(Cache, EMaterialParameterType::Vector, VectorInput, Program.ColorParameter) &&
	       CaptureParameter(Cache, EMaterialParameterType::Scalar, ScalarInput, Program.RoughnessParameter) &&
	       CaptureParameter(Cache, EMaterialParameterType::Texture,
	                        Exact<UMaterialExpressionTextureSampleParameter2D>(Inputs.EmissiveColor.Expression),
	                        Program.TextureParameter);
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
		if (bIndirect)
		{
			// Preserve the original default and its node identity even
			// when only one of the two inputs is nested in an expression.
			Out.VectorInput = VectorInput ? Indices.FindChecked(VectorInput) : INDEX_NONE;
			Out.ScalarInput = ScalarInput ? Indices.FindChecked(ScalarInput) : INDEX_NONE;
		}
		Out.Nodes = MoveTemp(Nodes);
		return CaptureParameters(Material, Out, VectorInput, ScalarInput);
	}

private:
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
		// Visit each edge before looking up the node. A direct output
		// can also be an operand of another expression.
		if (const auto* Color = Exact<UMaterialExpressionVectorParameter>(Expression))
		{
			if ((VectorInput && VectorInput != Color) || Color->bUseCustomPrimitiveData)
			{
				return INDEX_NONE;
			}
			VectorInput = Color;
			bIndirect |= Role != EPin::Color;
		}
		if (const auto* ScalarValue = Exact<UMaterialExpressionScalarParameter>(Expression))
		{
			if ((ScalarInput && ScalarInput != ScalarValue) || ScalarValue->bUseCustomPrimitiveData)
			{
				return INDEX_NONE;
			}
			ScalarInput = ScalarValue;
			bIndirect |= Role != EPin::Roughness;
		}
		if (const int32* Existing = Indices.Find(Expression))
		{
			// An unfinished expression denotes a cycle.
			return *Existing;
		}
		TGuardValue<int32> Guard(Depth, Depth + 1);
		Indices.Add(Expression, INDEX_NONE);
		const int32 Result = Emit(Expression);
		Indices.FindChecked(Expression) = Result;
		return Result;
	}

	const UMaterialExpressionVectorParameter* VectorInput = nullptr;
	const UMaterialExpressionScalarParameter* ScalarInput = nullptr;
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
	if (!IsSurface(Material, bUnlit))
	{
		Error =
		    TEXT("Expected a single-sided opaque surface with only lit color and roughness or unlit emissive color.");
		return false;
	}

	FProgram Program;
	const TCHAR* Path = TemplatePath;
	if (!Material.GetReferencedTextures().IsEmpty())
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
		if (!CaptureParameters(Material, Program, nullptr, nullptr))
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
		if (!FCompiler().Compile(Material, Program))
		{
			Error = TEXT("Unsupported surface expression, component mask, parameter binding or graph topology.");
			return false;
		}
	}

	auto* Template = LoadObject<UMaterial>(nullptr, Path);
	if (!IsValid(Template) || Template->GetClass() != UMaterial::StaticClass() || Template->GetPathName() != Path ||
	    !ModContent::MaterialIR::IsTemplate(*Template) || !IsSurface(*Template, bUnlit) ||
	    !IsTemplateGraph(*Template, Program.Kind) || !CompatibleSettings(Material, *Template) ||
	    !ModContent::MaterialIR::EncodeProgram(*Template, Program.Template))
	{
		Error = TEXT("The installed surface shader does not support this material's bindings or rendering settings.");
		return false;
	}
	return ModContent::SurfaceIR::Encode(Program, Slot, Error);
}
} // namespace Mod::Editor
