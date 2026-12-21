// Copyright (c) 2026 Nelaric Contributors
/** @file ModSurfaceProgram.h
 * @brief Describes portable inputs to lit and unlit surfaces.
 * @details The host supplies the complete shader program. The archive
 * contains a symbolic template identity and bounded arithmetic on
 * constants and global parameters with an optional texture binding.
 */
#pragma once

#include "Containers/StaticArray.h"
#include "ModPortableContent.h"
#include "Material/ModSurfaceChoices.h"
#include "Material/ModTextureSurfaces.h"

/// Platform-independent surface expressions shared by SDK and host.
namespace ModContent::SurfaceIR
{
/// Surface graphs use a distinct tag from base and instance selectors.
inline constexpr uint8 SurfaceTag = 'S';
/// Instance streams end after the inline maps, even for identical graphs.
inline constexpr uint8 SurfaceInstanceTag = 'I';

/** @brief Distinguishes expression graphs from exact host imports.
 * @param Slot Material resource to inspect before decoding.
 * @return True when the body is a surface graph.
 */
inline bool IsSurface(const FResourceSlot& Slot)
{
	return Slot.Kind.Equals(TEXT("Material"), ESearchCase::CaseSensitive) && !Slot.Input.IsEmpty() &&
	       (Slot.Input[0] == SurfaceTag || Slot.Input[0] == SurfaceInstanceTag);
}

/// Bound the entire table before allocating texture symbols or entries.
inline constexpr int32 MaxTextureBindings = TextureRoleCount * FTextureChoice::Count;

/// Maximum number of scalar and vector bindings in one surface.
inline constexpr int32 MaxNumericInputs = 32;

/// Exact UE 5.6 asset providing the two lit surface bindings.
inline constexpr TCHAR TemplatePath[] = TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial");

/// Installed shader owner for an unlit emissive color.
inline constexpr TCHAR ColorTemplatePath[] =
    TEXT("/Engine/ArtTools/RenderToTexture/Materials/Debug/M_Emissive_Color.M_Emissive_Color");

/// Installed shader owner for an unlit, unmodified 2D texture sample.
inline constexpr TCHAR TextureTemplatePath[] =
    TEXT("/Engine/EngineMaterials/EmissiveTexturedMaterial.EmissiveTexturedMaterial");

/// Two-sided additive unlit shader with a color and a 2D sample.
inline constexpr TCHAR AdditiveTemplatePath[] =
    TEXT("/Engine/EngineMaterials/EmissiveMeshMaterial.EmissiveMeshMaterial");

/// Shader interface and interpretation of the surface outputs.
enum class EKind : uint8
{
	/// Uniform base color and roughness.
	Lit,
	/// Uniform emissive color.
	UnlitColor,
	/// RGB from a single 2D texture with default sampling.
	UnlitTexture,
	/// Modulate a sample with RGB and use A for the second shader input.
	AdditiveTexture,
	/// Use RGB and a scalar with an optional particle color or alpha.
	SolidColor
};

/** @brief Identifies shader layouts using the complete RGBA input.
 * @param Kind Native uniform interface.
 * @return True when A carries the independent secondary output.
 */
inline constexpr bool UsesTint(EKind Kind)
{
	return Kind == EKind::AdditiveTexture || Kind == EKind::SolidColor;
}

/// Maximum number of expressions, including implicit constants.
inline constexpr int32 MaxNodes = 256;

/// Step limit per output. Tint and opacity share one RGBA budget.
inline constexpr int32 MaxExpressionSteps = 16 * MaxNodes;

/// Reserved operations for the normalized row and float4 packing.
inline constexpr int32 AtlasSteps = 10;

/// Supported operations on scalar and color values.
enum class EOperation : uint8
{
	/// Broadcast one scalar to the requested channels.
	Scalar,
	/// Supply three linear color channels.
	RGB,
	/// Supply four linear color channels.
	RGBA,
	/// Add two inputs.
	Add,
	/// Subtract the second input from the first.
	Subtract,
	/// Multiply two inputs.
	Multiply,
	/// Divide by a nonzero input.
	Divide,
	/// Interpolate between two inputs with a third input as weight.
	Lerp,
	/// Select Default, ES3_1, SM5 or SM6.
	Feature,
	/// Select Default, Low, High, Medium or Epic.
	Quality,
	/// Select input components in RGBA order.
	Channels,
	/// Concatenate two values with at most four components in total.
	Append,
	/// Take the smaller value in each component.
	Min,
	/// Take the larger value in each component.
	Max,
	/// Take the absolute value of each component.
	Abs,
	/// Clamp each component to the unit interval.
	Saturate,
	/// Round each component toward negative infinity.
	Floor,
	/// Round each component toward positive infinity.
	Ceil,
	/// Subtract the floor from each component.
	Frac,
	/// Map each component to negative one, zero or one.
	Sign,
	/// Round each component toward zero.
	Trunc,
	/// Compute the scalar dot product of two equal-width values.
	Dot,
	/// Return the Euclidean magnitude as a scalar.
	Length,
	/// Normalize with the UE preshader's minimum divisor.
	Normalize,
	/// Compute the cross product of two three-component vectors.
	Cross,
	/// Round each component to the nearest integer using UE rules.
	Round,
	/// Take the sine of a scalar angle in radians.
	Sin,
	/// Take the cosine of a scalar angle in radians.
	Cos,
	/// Return the scalar arctangent in radians.
	Atan,
	/// Signed remainder with a fixed scalar or equal-width divisor.
	Fmod,
	/// Componentwise square root of a nonnegative input.
	Sqrt,
	/// Default, mobile, deferred and forward rendering inputs.
	ShadingPath,
	/// Required No and Yes inputs for virtual texture support.
	VirtualTexture,
	/// UE's signed periodic hint for a live uniform panner offset.
	Periodic
};

/// A single node in evaluation order. Edges only point backwards.
struct FNode
{
	/// Determines the number and interpretation of the operands.
	EOperation Op = EOperation::Scalar;
	/// Constant value for a scalar, RGB or RGBA operation.
	FLinearColor Literal = FLinearColor::Black;
	/// Input indices. Missing switch overrides inherit input zero.
	int32 Inputs[5] = {INDEX_NONE, INDEX_NONE, INDEX_NONE, INDEX_NONE, INDEX_NONE};
	/// Channels mask in RGBA order, with R in bit zero. Zero otherwise.
	uint8 Channels = 0;
};

/// Immutable renderer settings captured before worker-side specialization.
struct FTarget
{
	/// Name of the active feature level.
	FStringView FeatureLevel;
	/// The host shader platform's forward rendering setting.
	bool bForwardShading;
	/// UE virtual texture support for the active shader platform.
	bool bVirtualTexturing;

	/** @brief Resolves a target for a single compiled shader variant.
	 * @param QualityLevel Validated engine quality or universal map.
	 * @return Device pins. Feature zero indicates an unsupported RHI.
	 */
	FPermutation Permutation(int32 QualityLevel) const
	{
		const int32 Feature = FeatureLevel == TEXT("ES3_1") ? 1
		                      : FeatureLevel == TEXT("SM5") ? 2
		                      : FeatureLevel == TEXT("SM6") ? 3
		                                                    : 0;
		return FPermutation::ForDevice(Feature, QualityLevel, bForwardShading, bVirtualTexturing);
	}
};

/** @brief Resolves a switch in a graph validated by the decoder.
 * @param Node A renderer or quality switch.
 * @param Permutation Pins for this shader variant.
 * @return The chosen operand, including fallback to the default.
 */
inline int32 SelectInput(const FNode& Node, const FPermutation& Permutation)
{
	const int32 Pin = Node.Op == EOperation::Feature       ? Permutation.Feature
	                  : Node.Op == EOperation::Quality     ? Permutation.Quality
	                  : Node.Op == EOperation::ShadingPath ? Permutation.Path
	                                                       : int32(Permutation.bVirtualTexturing);
	return FPermutation::Select(Node.Inputs, Pin);
}

/// An overridable literal. Its node determines the parameter type.
struct FNumericInput
{
	/// Node holding the original scalar or four-channel default.
	int32 Node = INDEX_NONE;
	/// Global material parameter including its numeric suffix.
	FString Name;
};

/// A texture binding with a role fixed by the shader recipe.
struct FTextureInput
{
	/// Lowercase logical object path.
	FString Path;
	/// Optional global instance binding.
	FString Parameter;
	/// Position in the owning material's referenced texture array.
	int32 Index = INDEX_NONE;
};

/// Uniform coordinates of one curve atlas read. A plain sample has none.
struct FAtlasInput
{
	/// Scalar expression driving the horizontal coordinate.
	int32 Time = INDEX_NONE;
	/// Global scalar parameter selecting the zero-based row.
	int32 Row = INDEX_NONE;
	/// Height of the lookup image, including empty rows.
	int32 Height = 0;

	/** @brief Checks whether this sample needs the atlas shader.
	 * @return True for a binding with a lookup image.
	 */
	bool IsSet() const
	{
		return Height > 0;
	}

	/** @brief Compares the coordinate expressions and image height.
	 * @param Other Another binding of the same texture.
	 * @return True when both reads have the same coordinates.
	 */
	bool operator==(const FAtlasInput& Other) const = default;
};

/// The sampler type follows the binding chosen for each variant.
struct FTextureAlternative : FTextureInput
{
	/// Whether this texture was authored with virtual streaming.
	bool bVirtual = false;
	/// Coordinates for an alternative color atlas.
	FAtlasInput Atlas;
};

/// Additional bindings of a single sample role in first-use order.
struct FTextureRoute
{
	/// Maps target pins to the base binding or a one-based alternative.
	FTextureChoice Choice;
	/// Each additional binding retains its own default and parameter.
	TArray<FTextureAlternative> Extras;
};

/// An immutable view into an already decoded material program.
struct FTextureView
{
	/// Lowercase package and object path.
	const FString& Path;
	/// Empty for a literal texture.
	const FString& Parameter;
	/// Position in the source cache, shared by equal default textures.
	int32 Index;
	/// Whether this source requires a virtual sampler on capable devices.
	bool bVirtual;
	/// Coordinates of the selected image, empty for ordinary samples.
	FAtlasInput Atlas;
};

/// A surface shader interface shared by a material and its instances.
struct FProgram
{
	/// Canonical host identity or a recipe ID and sampler mask.
	TArray<uint8> Template;
	/// Expressions in dependency order for the uniform outputs.
	TArray<FNode> Nodes;
	/// Base or emissive color, or RGBA tint. Unset for an untinted sample.
	int32 Color = INDEX_NONE;
	/// Perceptual roughness node for a lit surface only.
	int32 Roughness = INDEX_NONE;
	/// Second uniform root for opacity or roughness, packed into alpha.
	int32 Opacity = INDEX_NONE;
	/// Alpha root for the other blend family, sharing the same node table.
	int32 AlternateAlpha = INDEX_NONE;
	/// Emission for a lit shader or base color for an unlit shader.
	int32 AlternateColor = INDEX_NONE;
	/// Unlit coverage for a lit shader or roughness for an unlit shader.
	int32 AlternateLightingAlpha = INDEX_NONE;
	/// Selects the permitted host template and output schema.
	EKind Kind = EKind::Lit;
	/// Lowercase logical object path for the color sample.
	FString TexturePath;
	/// Color sample ordinal in the expression cache.
	int32 TextureIndex = 0;
	/// Optional tangent-space normal map.
	FTextureInput Normal;
	/// Optional occlusion, roughness and metallic map.
	FTextureInput ORM;
	/// Optional linear texture used only for opacity masking.
	FTextureInput Coverage;
	/// Separate color texture sampled by the emissive expression.
	FTextureInput Emission;
	/// Global vector input name including its number, empty for a literal.
	FString ColorParameter;
	/// Global scalar input name including its number, empty for a literal.
	FString RoughnessParameter;
	/// Global texture input name, empty for a non-parameter sample.
	FString TextureParameter;
	/// Dynamic scalar and vector inputs in graph emission order.
	TArray<FNumericInput> NumericInputs;
	/** @brief Surface transform roots in TransformParameters order.
	 * @details Transforms hold XY scale and ZW offset. Each pan has
	 * XY speed, a real-time flag in Z and a fractional flag in W.
	 * Its loop controls hold XY scale after panning, the period in
	 * seconds in Z and an enable flag in W. Each UV set contributes
	 * XY weights for the raw pair and ZW for the unmirrored pair.
	 * SpeedTree controls hold modes, world-space bending and the
	 * per-branch billboard threshold. Masked color samples can use
	 * two RGBA projections, interpolation and a final gain and bias.
	 */
	TStaticArray<int32, TransformRootCount> Transforms{InPlace, INDEX_NONE};
	/// Selects UE's constant instance stream for static surface overrides.
	bool bStaticInstance = false;
	/// Unrounded material property, independent of uniform parameters.
	float ClipValue = DefaultMaskClip;
	/// Coordinates for the default color sample.
	FAtlasInput Atlas;
	/// Color, normal, ORM, coverage and emission choices in shader binding order.
	FTextureRoute Routes[TextureRoleCount];

	/** @brief Tests for separate base color and emission inputs.
	 * @return True when both shading expressions are present.
	 */
	bool HasLightingInputs() const
	{
		return (DeclaredFlags() & LightingInputs) != 0;
	}

	/** @brief Identifies the active tint when both colors are available.
	 * @return True when the tint drives lit base color.
	 */
	bool UsesBaseColor() const
	{
		const auto* Recipe = HasLightingInputs() ? TextureSurface(Template[0]) : nullptr;
		return Recipe && Recipe->bLit;
	}

	/** @brief Determines whether the host must evaluate lit emission.
	 * @return False for UE's default black RGB literal. Vector parameters
	 * remain live even when their default value is black.
	 */
	bool UsesLitEmission() const
	{
		if (!UsesBaseColor() || !Nodes.IsValidIndex(AlternateColor))
		{
			return false;
		}
		const FNode& Root = Nodes[AlternateColor];
		return Root.Op != EOperation::RGB || Root.Literal.R != 0.f || Root.Literal.G != 0.f || Root.Literal.B != 0.f;
	}

	/** @brief Tests whether emission can occupy the shader's only color slot.
	 * @return True when the active unlit shader never reads the base map.
	 */
	bool UsesEmissionOnly() const
	{
		const auto* Recipe = HasEmissionTexture() ? TextureSurface(Template[0]) : nullptr;
		if (!Recipe || Recipe->bLit)
		{
			return false;
		}
		if (Recipe->Blend == ESurfaceBlend::Masked)
		{
			// An unlit shader has no ORM. An explicit channel selection
			// here always refers to the independent emission sample.
			return HasCoverageTexture() || Transforms[PackedMask] != INDEX_NONE;
		}
		return !Recipe->bSampleAlpha || (DeclaredFlags() & OpacityEmission) != 0;
	}

	/** @brief Detects an active color that bypasses the primary sample.
	 * @return True for a uniform tint or separately sampled unlit emission.
	 */
	bool BypassesPrimaryColor() const
	{
		return HasLightingInputs() && Kind == EKind::AdditiveTexture &&
		       (!(DeclaredFlags() & (UsesBaseColor() ? BaseColorSample : EmissiveSample)) ||
		        (HasEmissionTexture() && !UsesBaseColor() && !UsesEmissionOnly()));
	}

	/** @brief Tests whether the program retains both alpha roots.
	 * @return True when either blend family can be selected.
	 */
	bool HasBlendInputs() const
	{
		return (DeclaredFlags() & BlendInputs) != 0;
	}

	/** @brief Tests whether the active shader hides the stored mask.
	 * @return True when the graph contains inactive mask inputs.
	 */
	bool HasInactiveMask() const
	{
		return (DeclaredFlags() & InactiveMask) != 0;
	}

	/** @brief Resolves a control for the selected blend mode.
	 * @param Index A transform root in shader binding order.
	 * @return Node index or INDEX_NONE for a missing or inactive input.
	 */
	int32 ActiveTransform(int32 Index) const
	{
		if (HasInactiveMask() &&
		    (Index >= MaskWeights || (Index < TreeControl && Index % TextureRoleCount == CoverageRole)))
		{
			return INDEX_NONE;
		}
		if (UsesEmissionOnly())
		{
			if (Index == PackedMask || (Index < TreeControl && Index % TextureRoleCount == EmissionRole))
			{
				return INDEX_NONE;
			}
			if (Index < TreeControl && Index % TextureRoleCount == 0)
			{
				return Transforms[Index + EmissionRole];
			}
		}
		return Transforms[Index];
	}

	/** @brief Tests for controls supplied by generated materials.
	 * @return True for authored UVs, vertex offsets or mask controls.
	 */
	bool HasTransforms() const
	{
		if (UsesLitEmission() || BypassesPrimaryColor() || (!HasInactiveMask() && ClipValue != DefaultMaskClip))
		{
			return true;
		}
		for (int32 Index = 0; Index < TransformRootCount; ++Index)
		{
			if (ActiveTransform(Index) != INDEX_NONE)
			{
				return true;
			}
		}
		return false;
	}

	/** @brief Reads the library template flags, including render state.
	 * @return Zero for an engine template.
	 */
	uint32 DeclaredFlags() const
	{
		return Template.Num() == SurfaceSelectorSize ? SurfaceFlags(Template.GetData()) : 0;
	}

	/** @brief Tests for a dedicated texture supplying opacity.
	 * @return True if this program declares a separate mask binding.
	 */
	bool HasCoverageTexture() const
	{
		return (DeclaredFlags() & CoverageSampler) != 0;
	}

	/** @brief Tests for two independent color samples.
	 * @return True when emission has its own texture and coordinates.
	 */
	bool HasEmissionTexture() const
	{
		return (DeclaredFlags() & EmissionSampler) != 0;
	}

	/** @brief Identifies the default color sampler in the wire header.
	 * @return True when the base sample carries atlas coordinates.
	 */
	bool BaseUsesAtlas() const
	{
		return (DeclaredFlags() & AtlasSampler) != 0;
	}

	/** @brief Tests all color options for curve atlas reads.
	 * @return True even when only an override uses an atlas.
	 */
	bool HasAtlas() const
	{
		return Atlas.IsSet() || Routes[0].Extras.ContainsByPredicate([](const FTextureAlternative& Input)
		                                                             { return Input.Atlas.IsSet(); });
	}

	/** @brief Tests whether any sampler uses multiple bindings.
	 * @return True when the texture switch extension is needed.
	 */
	bool HasTextureSwitch() const
	{
		for (const auto& Route : Routes)
		{
			if (!Route.Extras.IsEmpty())
			{
				return true;
			}
		}
		return false;
	}

	/** @brief Returns a binding without copying parameter or path strings.
	 * @param Role Color, normal, ORM, coverage or emission slot.
	 * @param Option Zero for the default or a one-based alternative.
	 * @pre The role and option must be within the decoded tables.
	 * @return View valid while the program remains unchanged.
	 */
	FTextureView Texture(int32 Role, int32 Option) const
	{
		if (Option)
		{
			const auto& Input = Routes[Role].Extras[Option - 1];
			return {Input.Path, Input.Parameter, Input.Index, Input.bVirtual, Input.Atlas};
		}
		const bool bVirtual = (DeclaredFlags() & (1u << Role)) != 0;
		if (!Role)
		{
			return {TexturePath, TextureParameter, TextureIndex, bVirtual, Atlas};
		}
		const FTextureInput& Input = Role == 1              ? Normal
		                             : Role == CoverageRole ? Coverage
		                             : Role == EmissionRole ? Emission
		                                                    : ORM;
		return {Input.Path, Input.Parameter, Input.Index, bVirtual, {}};
	}

	/** @brief Resolves one sample in a validated program.
	 * @param Role Color, normal, ORM, coverage or emission slot.
	 * @param Permutation Active target pins for this map.
	 * @return Binding of the texture actually sampled.
	 */
	FTextureView SelectTexture(int32 Role, const FPermutation& Permutation) const
	{
		const bool bEmissionOnly = UsesEmissionOnly();
		if ((Role == CoverageRole && HasInactiveMask()) || (Role == EmissionRole && bEmissionOnly))
		{
			static const FString Empty;
			return {Empty, Empty, INDEX_NONE, false, {}};
		}
		const int32 Source = !Role && bEmissionOnly ? EmissionRole : Role;
		return Texture(Source, Routes[Source].Choice.At(Permutation));
	}

	/** @brief Resolves the shader owner for the selected sample bindings.
	 * @param Pins Device and quality pins used for texture selection.
	 * @return Sampler mask for the selected image types and renderer.
	 */
	uint16 SamplerMask(const FPermutation& Pins) const
	{
		uint16 Mask = SelectTexture(0, Pins).Atlas.IsSet() ? AtlasSampler : 0;
		// UE uses the blend state on mobile and pixel coverage on
		// forward shaders. Deferred desktop passes use ordinary clipping.
		if (!HasInactiveMask() && (Pins.Path == 1 || Pins.Path == 3))
		{
			Mask |= DeclaredFlags() & AlphaToCoverage;
		}
		if (!HasInactiveMask() && HasCoverageTexture())
		{
			Mask |= CoverageSampler;
		}
		if (HasEmissionTexture() && !UsesEmissionOnly())
		{
			Mask |= EmissionSampler;
		}
		if (Pins.bVirtualTexturing)
		{
			for (int32 Role = 0; Role < TextureRoleCount; ++Role)
			{
				Mask |= uint8(SelectTexture(Role, Pins).bVirtual) << Role;
			}
		}
		if (Transforms[TreeControl] != INDEX_NONE)
		{
			return Mask | TreeSampler;
		}
		// Virtual and atlas templates already include the UV parameters.
		return !Mask && HasTransforms() ? TransformedSampler : Mask;
	}
};

/// Results using the parameter defaults for one device and quality.
struct FValues
{
	/// Base color, emissive color or additive RGBA tint before texture sampling.
	FLinearColor Color = FLinearColor::Black;
	/// Perceptual roughness before shader clamping.
	float Roughness = 0.5f;
};

/** @brief Writes a bounded graph in canonical node order.
 * @param Program Expression sequence compiled from the editor.
 * @param Out Receives a complete Material resource on success.
 * @param Error Receives a diagnostic on failure.
 * @return True for a valid template and finite, typed expressions.
 */
MODCONTENTFORMAT_API bool Encode(const FProgram& Program, FResourceSlot& Out, FString& Error);

/** @brief Reads a portable surface without loading any assets.
 * @param Slot Untrusted Material resource.
 * @param Out Receives the decoded program on success.
 * @param Error Receives a diagnostic on failure.
 * @validation Limits counts and rejects extra bytes, invalid references,
 * mismatched bindings and unsupported or unused operations.
 * @return True when all selectors and expressions are well formed.
 */
MODCONTENTFORMAT_API bool Decode(const FResourceSlot& Slot, FProgram& Out, FString& Error);

/** @brief Specializes a surface for a constant material instance.
 * @param Slot Base material program using the installed surface library.
 * @param Blend Effective blend mode after resolving the parent chain.
 * @param bLit Whether to use the default lit shading model.
 * @param bTwoSided Effective culling mode.
 * @param ClipValue Unrounded threshold, also kept for an inactive mask.
 * @param Out Receives a canonical program with the resolved alpha root.
 * @param Error Diagnostic on failure.
 * @return True when the library has a matching permutation.
 */
MODCONTENTFORMAT_API bool BuildSurfaceInstance(const FResourceSlot& Slot, ESurfaceBlend Blend, bool bLit,
                                               bool bTwoSided, float ClipValue, FResourceSlot& Out, FString& Error);

/** @brief Evaluates the graph using the target renderer's switch pins.
 * @param Program Validated portable graph.
 * @param Target Renderer settings supplied by the installed game.
 * @param QualityLevel UE quality index or four for the default.
 * @param Out Receives the specialized uniform values.
 * @param Error Receives a diagnostic on failure.
 * @return True for a valid graph and device selection.
 */
MODCONTENTFORMAT_API bool Evaluate(const FProgram& Program, const FTarget& Target, int32 QualityLevel, FValues& Out,
                                   FString& Error);
} // namespace ModContent::SurfaceIR
