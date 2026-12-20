// Copyright (c) 2026 Nelaric Contributors
/** @file ModSurfaceProgram.h
 * @brief Describes portable inputs to lit and unlit surfaces.
 * @details The host supplies the complete shader program. The archive
 * contains a symbolic template identity and bounded arithmetic on
 * constants and global parameters with an optional texture binding.
 */
#pragma once

#include "ModPortableContent.h"
#include "Material/ModSurfaceChoices.h"

/// Platform-independent surface expressions shared by SDK and host.
namespace ModContent::SurfaceIR
{
/// Protocol revision for a Material slot carrying surface expressions.
inline constexpr uint32 Version = 3;

/// Protocol revision for unlit colors and direct 2D texture samples.
inline constexpr uint32 UnlitVersion = 4;

/// Revision preserving the global names of direct material parameters.
inline constexpr uint32 NamedVersion = 5;

/// Revision binding numeric parameters to operands within the graph.
inline constexpr uint32 ExpressionVersion = 6;

/// Revision with an ordered table of global numeric inputs.
inline constexpr uint32 MultiInputVersion = 7;

/// Revision for a tinted 2D sample with independent additive opacity.
inline constexpr uint32 AdditiveVersion = 8;

/// Revision with channel selection and extended arithmetic.
inline constexpr uint32 ExtendedVersion = 9;

/// Revision with vector geometry and scalar trigonometry.
inline constexpr uint32 MathVersion = 10;

/// Revision for a texture with separate tint and opacity graphs.
inline constexpr uint32 AdditiveGraphVersion = 11;

/// Revision for a plugin shader selected by its texture recipe.
inline constexpr uint32 TextureSurfaceVersion = 12;

/// Revision for RGB and a scalar with no texture or sampler dependency.
inline constexpr uint32 SolidSurfaceVersion = 13;

/// Library surfaces with a runtime choice of rendering path.
inline constexpr uint32 ShadingPathVersion = 14;

/// Surface with device-dependent texture references or instance bindings.
inline constexpr uint32 TextureSwitchVersion = 15;

/// A shader can read color, normal and ORM with separate selectors.
inline constexpr int32 TextureRoleCount = 3;

/// Bound the entire table before allocating texture symbols or entries.
inline constexpr int32 MaxTextureBindings = TextureRoleCount * FTextureChoice::Count;

/** @brief Distinguishes the built-in library from legacy engine imports.
 * @param SlotVersion Material resource revision.
 * @return True when the slot has a one-byte library selector.
 */
inline constexpr bool IsLibraryVersion(uint32 SlotVersion)
{
	return SlotVersion == TextureSurfaceVersion || SlotVersion == SolidSurfaceVersion ||
	       SlotVersion == ShadingPathVersion || SlotVersion == TextureSwitchVersion;
}

/** @brief Identifies paired RGB and scalar expression streams.
 * @param SlotVersion Material resource revision from the archive.
 * @return True for tinted samples with separate numeric roots.
 */
inline constexpr bool IsTintGraph(uint32 SlotVersion)
{
	return SlotVersion == AdditiveGraphVersion || IsLibraryVersion(SlotVersion);
}

/** @brief Identifies layouts with one RGBA uniform.
 * @param SlotVersion Material resource revision from the archive.
 * @return True for a direct RGBA tint or a pair of numeric outputs.
 */
inline constexpr bool IsTintedVersion(uint32 SlotVersion)
{
	return SlotVersion == AdditiveVersion || IsTintGraph(SlotVersion);
}

/** @brief Identifies graphs using the extended numeric input table.
 * @param SlotVersion Material resource revision from the archive.
 * @return True for the supported extended graph revisions.
 */
inline constexpr bool IsExtendedVersion(uint32 SlotVersion)
{
	return SlotVersion == ExtendedVersion || SlotVersion == MathVersion;
}

/** @brief Identifies the legacy additive material formats.
 * @param SlotVersion Material resource revision from the archive.
 * @return True when the blend mode is always additive.
 */
inline constexpr bool IsAdditiveVersion(uint32 SlotVersion)
{
	return SlotVersion == AdditiveVersion || SlotVersion == AdditiveGraphVersion;
}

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
	ShadingPath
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
		return FPermutation::ForDevice(Feature, QualityLevel, bForwardShading);
	}
};

/** @brief Resolves a switch in a graph validated by the decoder.
 * @param Node A feature, shading path or quality switch.
 * @param Permutation Pins for this shader variant.
 * @return The chosen operand, including fallback to the default.
 */
inline int32 SelectInput(const FNode& Node, const FPermutation& Permutation)
{
	const int32 Pin = Node.Op == EOperation::Feature   ? Permutation.Feature
	                  : Node.Op == EOperation::Quality ? Permutation.Quality
	                                                   : Permutation.Path;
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

/// Additional bindings of a single sample role in first-use order.
struct FTextureRoute
{
	/// Maps target pins to the base binding or a one-based alternative.
	FTextureChoice Choice;
	/// Each additional binding retains its own default and parameter.
	TArray<FTextureInput> Extras;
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
};

/// A base material with one fixed shader interface.
struct FProgram
{
	/// Canonical v2 identity or a one-byte plugin shader selector.
	TArray<uint8> Template;
	/// Expressions in dependency order for the uniform outputs.
	TArray<FNode> Nodes;
	/// Base or emissive color, or RGBA tint. Unset for an untinted sample.
	int32 Color = INDEX_NONE;
	/// Perceptual roughness node for a lit surface only.
	int32 Roughness = INDEX_NONE;
	/// Second uniform root for opacity or roughness, packed into alpha.
	int32 Opacity = INDEX_NONE;
	/// Selects the permitted host template and output schema.
	EKind Kind = EKind::Lit;
	/// Lowercase logical object path for the color sample.
	FString TexturePath;
	/// Color sample ordinal. All older formats use zero.
	int32 TextureIndex = 0;
	/// Optional tangent-space normal map.
	FTextureInput Normal;
	/// Optional occlusion, roughness and metallic map.
	FTextureInput ORM;
	/// Global vector input name including its number, empty for a literal.
	FString ColorParameter;
	/// Global scalar input name including its number, empty for a literal.
	FString RoughnessParameter;
	/// Global texture input name, empty for a non-parameter sample.
	FString TextureParameter;
	/// RGBA default node for an expression's RGB parameter, if present.
	int32 VectorInput = INDEX_NONE;
	/// Scalar default node for an expression parameter, if present.
	int32 ScalarInput = INDEX_NONE;
	/// Bindings in node order. Revisions 9 and later allow an empty table.
	TArray<FNumericInput> NumericInputs;
	/// Color, normal and ORM choices, in shader binding order.
	FTextureRoute Routes[TextureRoleCount];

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
	 * @param Role Color, normal or ORM slot.
	 * @param Option Zero for the default or a one-based alternative.
	 * @pre The role and option must be within the decoded tables.
	 * @return View valid while the program remains unchanged.
	 */
	FTextureView Texture(int32 Role, int32 Option) const
	{
		if (!Option && !Role)
		{
			return {TexturePath, TextureParameter, TextureIndex};
		}
		const FTextureInput& Input = Option ? Routes[Role].Extras[Option - 1] : (Role == 1 ? Normal : ORM);
		return {Input.Path, Input.Parameter, Input.Index};
	}

	/** @brief Resolves one sample in a validated program.
	 * @param Role Color, normal or ORM slot.
	 * @param Permutation Active target pins for this map.
	 * @return Binding of the texture actually sampled.
	 */
	FTextureView SelectTexture(int32 Role, const FPermutation& Permutation) const
	{
		return Texture(Role, Routes[Role].Choice.At(Permutation));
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

/** @brief Evaluates older graphs without rendering path switches.
 * @param Program Decoded expression sequence.
 * @param FeatureLevel Active feature level name.
 * @param QualityLevel UE quality index or four for the default branch.
 * @param Out Receives color, additive opacity in alpha, and roughness.
 * @param Error Receives a diagnostic on failure.
 * @return False for untinted samples, invalid graphs or unknown targets.
 */
MODCONTENTFORMAT_API bool Evaluate(const FProgram& Program, FStringView FeatureLevel, int32 QualityLevel, FValues& Out,
                                   FString& Error);
} // namespace ModContent::SurfaceIR
