// Copyright (c) 2026 Nelaric Contributors
/** @file ModTextureSurfaces.h
 * @brief Identifies the texture shaders cooked by a portable host.
 */
#pragma once

#include "CoreTypes.h"
#include "Containers/StringView.h"
#include "Math/Color.h"

/// Stable host shader permutations shared across SDK and game.
namespace ModContent::SurfaceIR
{
/// Recipe ID followed by three bytes of little-endian flags.
inline constexpr int32 SurfaceSelectorSize = 4;

/** @brief Encodes the same selector for the SDK and host catalog.
 * @param Recipe One-based material library index.
 * @param Flags Sampler and render state flags.
 * @param Out Receives the platform-independent selector bytes.
 */
inline constexpr void WriteSurfaceSelector(uint8 Recipe, uint32 Flags, uint8 (&Out)[SurfaceSelectorSize])
{
	Out[0] = Recipe;
	Out[1] = uint8(Flags);
	Out[2] = uint8(Flags >> 8);
	Out[3] = uint8(Flags >> 16);
}

/** @brief Reads sampler and render state flags in wire order.
 * @param Selector Validated buffer of SurfaceSelectorSize bytes.
 * @return The combined flags before checking the selected recipe.
 */
inline constexpr uint32 SurfaceFlags(const uint8* Selector)
{
	return uint32(Selector[1]) | (uint32(Selector[2]) << 8) | (uint32(Selector[3]) << 16);
}

/// The first color lookup uses a curve atlas.
inline constexpr uint16 AtlasSampler = 512;
/// A second color sample provides the emissive input.
inline constexpr uint16 EmissionSampler = 1024;
/// Host vector supplying the atlas time and normalized row position.
inline constexpr TCHAR AtlasCoordinates[] = TEXT("UMF_AtlasUV");

/// Ordinary texture template with independent coordinate controls.
inline constexpr uint8 TransformedSampler = 64;
/// Generated shader with native SpeedTree world position offset.
inline constexpr uint8 TreeSampler = 32;
/// An independent linear opacity texture supplies the mask.
inline constexpr uint8 CoverageSampler = 128;
/// Native alpha-to-coverage state for a masked surface shader.
inline constexpr uint16 AlphaToCoverage = 256;
/// An opaque program retains mask inputs for its masked descendants.
inline constexpr uint32 InactiveMask = 65536;
/// Both opacity inputs are available for unlit instance overrides.
inline constexpr uint32 BlendInputs = 131072;
/// Transparent opacity reads the separate emissive sample alpha.
inline constexpr uint32 OpacityEmission = 262144;
/// The transparent shader multiplies opacity by the color texture alpha.
inline constexpr uint16 OpacitySample = 2048;
/// Draw the transparent version before depth of field.
inline constexpr uint16 OpacityBeforeDOF = 4096;
/// The base and emissive expressions have independent roots.
inline constexpr uint16 LightingInputs = 8192;
/// Base color uses a texture sample.
inline constexpr uint16 BaseColorSample = 16384;
/// Emissive uses a texture sample.
inline constexpr uint16 EmissiveSample = 32768;
/// Graph metadata excluded from cooked sampler selectors.
inline constexpr uint32 GraphFlags = InactiveMask | BlendInputs | OpacityEmission | OpacitySample | OpacityBeforeDOF |
                                     LightingInputs | BaseColorSample | EmissiveSample;
/// Color, normal, ORM, coverage and emission have independent coordinates.
inline constexpr int32 TextureRoleCount = 5;
/// Binding index for the separate opacity texture.
inline constexpr int32 CoverageRole = 3;
/// Binding index for an independent emissive color sample.
inline constexpr int32 EmissionRole = 4;
/// Low bits select the virtual texture roles in binding order.
inline constexpr uint8 VirtualRoles = (1u << TextureRoleCount) - 1;
/// Highest mask considered by the package generator.
inline constexpr uint16 LastSamplerMask =
    EmissionSampler | AlphaToCoverage | CoverageSampler | TreeSampler | AtlasSampler | VirtualRoles;
/// Independent clock-driven offsets for one texture read.
inline constexpr int32 MaxUVPans = 2;
/// First group of raw XY and unmirrored ZW weights by UV channel.
inline constexpr int32 UVSourceStart = (1 + 2 * MaxUVPans) * TextureRoleCount;
/// GPU skinning supplies at most four coordinate pairs.
inline constexpr int32 MaxUVChannels = 4;
/// Slate font draws support at most two coordinate pairs.
inline constexpr int32 UIUVChannels = 2;
/// Geometry, wind quality, LOD mode and previous-frame wind selection.
inline constexpr int32 TreeControl = UVSourceStart + MaxUVChannels * TextureRoleCount;
/// World-space bend vector with a separate connected-input flag.
inline constexpr int32 TreeBend = TreeControl + 1;
/// Red holds the authored billboard threshold. GBA are reserved.
inline constexpr int32 TreeFacing = TreeBend + 1;
/// All SpeedTree parameters supplied by the generated host shader.
inline constexpr uint64 TreeControls = (1ull << TreeControl) | (1ull << TreeBend) | (1ull << TreeFacing);
/// RGBA coefficients for the unmodified opacity mask source.
inline constexpr int32 MaskWeights = TreeFacing + 1;
/// Coefficients of the second input to the mask interpolation.
inline constexpr int32 MaskTarget = MaskWeights + 1;
/// Interpolation alpha, target offset, output gain and output offset.
inline constexpr int32 MaskSettings = MaskTarget + 1;
/// Selects ORM in R or emission in G as the mask source.
inline constexpr int32 PackedMask = MaskSettings + 1;
/// Controls used by generated shaders for textured opacity masks.
inline constexpr uint64 MaskControls = (1ull << MaskWeights) | (1ull << MaskTarget) | (1ull << MaskSettings);
/// Number of controls backed by portable graph expressions.
inline constexpr int32 TransformRootCount = PackedMask + 1;
/// Host vector for the material's fixed opacity mask clip value.
inline constexpr int32 MaskClip = TransformRootCount;
/// Lit emission RGB and a flag for multiplying by the color sample.
inline constexpr int32 LitEmission = MaskClip + 1;
/// Selects the primary sample or the alternate tint for the active shader.
inline constexpr int32 TintSample = LitEmission + 1;
/// Input vectors supplied by the lighting part of a generated shader.
inline constexpr uint64 LightingControls = (1ull << LitEmission) | (1ull << TintSample);
/// Number of controls in the generated shader.
inline constexpr int32 TransformCount = TintSample + 1;
/// Default material property in the UE 5.6 installed build.
inline constexpr float DefaultMaskClip = 0.3333f;
/// Two vector constants, two range operations and a truncation.
inline constexpr int32 TreeModeSteps = 5;
/// Default threshold on an unmodified UE SpeedTree expression.
inline constexpr float TreeBillboardThreshold = 0.9f;
/// Each UV group follows texture binding order.
inline constexpr const TCHAR* TransformParameters[] = {
    TEXT("UMF_ColorUV"),       TEXT("UMF_NormalUV"),     TEXT("UMF_MasksUV"),      TEXT("UMF_CoverageUV"),
    TEXT("UMF_EmissionUV"),    TEXT("UMF_ColorPan"),     TEXT("UMF_NormalPan"),    TEXT("UMF_MasksPan"),
    TEXT("UMF_CoveragePan"),   TEXT("UMF_EmissionPan"),  TEXT("UMF_ColorLoop"),    TEXT("UMF_NormalLoop"),
    TEXT("UMF_MasksLoop"),     TEXT("UMF_CoverageLoop"), TEXT("UMF_EmissionLoop"), TEXT("UMF_ColorPan2"),
    TEXT("UMF_NormalPan2"),    TEXT("UMF_MasksPan2"),    TEXT("UMF_CoveragePan2"), TEXT("UMF_EmissionPan2"),
    TEXT("UMF_ColorLoop2"),    TEXT("UMF_NormalLoop2"),  TEXT("UMF_MasksLoop2"),   TEXT("UMF_CoverageLoop2"),
    TEXT("UMF_EmissionLoop2"), TEXT("UMF_ColorUV0"),     TEXT("UMF_NormalUV0"),    TEXT("UMF_MasksUV0"),
    TEXT("UMF_CoverageUV0"),   TEXT("UMF_EmissionUV0"),  TEXT("UMF_ColorUV1"),     TEXT("UMF_NormalUV1"),
    TEXT("UMF_MasksUV1"),      TEXT("UMF_CoverageUV1"),  TEXT("UMF_EmissionUV1"),  TEXT("UMF_ColorUV2"),
    TEXT("UMF_NormalUV2"),     TEXT("UMF_MasksUV2"),     TEXT("UMF_CoverageUV2"),  TEXT("UMF_EmissionUV2"),
    TEXT("UMF_ColorUV3"),      TEXT("UMF_NormalUV3"),    TEXT("UMF_MasksUV3"),     TEXT("UMF_CoverageUV3"),
    TEXT("UMF_EmissionUV3"),   TEXT("UMF_SpeedTree"),    TEXT("UMF_TreeBend"),     TEXT("UMF_TreeFacing"),
    TEXT("UMF_MaskWeights"),   TEXT("UMF_MaskTarget"),   TEXT("UMF_MaskSettings"), TEXT("UMF_PackedMask"),
    TEXT("UMF_MaskClip"),      TEXT("UMF_LitEmission"),  TEXT("UMF_TintSample")};

/** @brief Checks the UE opacity mask clip interval.
 * @param Value Material property before shader literal formatting.
 * @return True for finite values from zero through one.
 */
inline bool ValidMaskClip(float Value)
{
	return FMath::IsFinite(Value) && Value >= 0.f && Value <= 1.f;
}

/** @brief Checks a billboard threshold without changing it.
 * @param Value Authored threshold or a target switch alternative.
 * @return True for finite values in the closed unit interval.
 */
inline bool ValidTreeThreshold(float Value)
{
	return Value >= 0.f && Value <= 1.f;
}

/** @brief Finds a velocity and clock flag vector.
 * @param Pan Zero-based panner in the coordinate expression.
 * @param Role Texture role in shader binding order.
 * @return Index in TransformParameters.
 */
inline constexpr int32 PanMotionIndex(int32 Pan, int32 Role)
{
	return (1 + 2 * Pan) * TextureRoleCount + Role;
}

/** @brief Finds the scale and period of a panner.
 * @param Pan Zero-based panner in the coordinate expression.
 * @param Role Texture role in shader binding order.
 * @return Index in TransformParameters.
 */
inline constexpr int32 PanSettingsIndex(int32 Pan, int32 Role)
{
	return PanMotionIndex(Pan, Role) + TextureRoleCount;
}

/** @brief Tests one default SpeedTree selector.
 * @param Value Numeric value from the authored node or parameter.
 * @param Maximum Last valid UE enum entry.
 * @return True for a finite integral option in range.
 */
inline bool ValidTreeChoice(float Value, float Maximum)
{
	return Value >= 0.f && Value <= Maximum && Value == FMath::FloorToFloat(Value);
}

/** @brief Checks the installed SpeedTree node's discrete inputs.
 * @param Value Geometry, wind, LOD and accurate velocity values.
 * @return True when every lane is a valid UE 5.6 selection.
 */
inline bool ValidTreeControl(const FLinearColor& Value)
{
	return ValidTreeChoice(Value.R, 4.f) && ValidTreeChoice(Value.G, 6.f) && ValidTreeChoice(Value.B, 1.f) &&
	       ValidTreeChoice(Value.A, 1.f);
}

/** @brief Finds the weight vector for a particular sample.
 * @param Channel Zero-based UV set.
 * @param Role Texture role in shader binding order.
 * @return Index in TransformParameters.
 */
inline constexpr int32 UVWeightIndex(int32 Channel, int32 Role)
{
	return UVSourceStart + Channel * TextureRoleCount + Role;
}

/** @brief Identifies the controls the generated shader must expose.
 * @param Roles Active texture roles in binding order.
 * @param Channels Coordinate sets supported by this material domain.
 * @param Samplers Active atlas and vertex offset flags.
 * @param bMasked Whether the material uses opacity masking.
 * @return One bit per entry of TransformParameters.
 */
inline constexpr uint64 TransformMask(uint8 Roles, int32 Channels, uint16 Samplers, bool bMasked)
{
	static_assert(TransformCount <= 64);
	uint64 Mask = (Samplers & TreeSampler) ? TreeControls : 0;
	if (bMasked)
	{
		Mask |= 1ull << MaskClip;
	}
	if (bMasked && (Roles & 1))
	{
		Mask |= MaskControls;
		if ((Roles & (4 | (1u << EmissionRole))) && !(Samplers & CoverageSampler))
		{
			Mask |= 1ull << PackedMask;
		}
	}
	const bool bAtlas = (Samplers & AtlasSampler) != 0;
	const int32 Limit = UVWeightIndex(Channels, 0);
	for (int32 I = 0; I < TreeControl && I < Limit; ++I)
	{
		const int32 Role = I % TextureRoleCount;
		if ((Roles & (1u << Role)) && (Role != 0 || !bAtlas))
		{
			Mask |= 1ull << I;
		}
	}
	return Mask;
}

/** @brief Shares transform defaults across the SDK, cook and shader reader.
 * @param Index Entry in TransformParameters.
 * @return Neutral UV, SpeedTree or opacity mask controls.
 */
inline FLinearColor DefaultTransform(int32 Index)
{
	if (Index == TintSample)
	{
		return FLinearColor(1.f, 0.f, 0.f, 0.f);
	}
	if (Index == MaskClip)
	{
		return FLinearColor(DefaultMaskClip, 0.f, 0.f, 0.f);
	}
	if (Index == MaskSettings)
	{
		return FLinearColor(0.f, 0.f, 1.f, 0.f);
	}
	if (Index == MaskWeights)
	{
		return FLinearColor(0.f, 0.f, 0.f, 1.f);
	}
	if (Index == TreeFacing)
	{
		return FLinearColor(TreeBillboardThreshold, 0.f, 0.f, 0.f);
	}
	if (Index >= TextureRoleCount && Index < UVSourceStart && (Index / TextureRoleCount) % 2 == 0)
	{
		// A shader can evaluate the divisor even if the loop is disabled.
		return FLinearColor(1.f, 1.f, 1.f, 0.f);
	}
	const bool bUnit = Index < TextureRoleCount || (Index >= UVSourceStart && Index < UVWeightIndex(1, 0));
	return bUnit ? FLinearColor(1.f, 1.f, 0.f, 0.f) : FLinearColor(0.f, 0.f, 0.f, 0.f);
}

/// Which framebuffer or mask operation the host compiles.
enum class ESurfaceBlend : uint8
{
	/// Solid surface.
	Opaque,
	/// Discard pixels by sample alpha.
	Masked,
	/// Source alpha blending.
	Translucent,
	/// Add light to the destination.
	Additive
};

/** @brief Identifies shaders that read the material opacity pin.
 * @param Blend Active framebuffer operation.
 * @return True for translucent and additive blending.
 */
inline constexpr bool UsesOpacity(ESurfaceBlend Blend)
{
	return Blend == ESurfaceBlend::Translucent || Blend == ESurfaceBlend::Additive;
}

/// A cooked shader with RGBA controls and optional texture samples.
struct FTextureSurface
{
	/// Installed, immutable shader owner.
	const TCHAR* Path;
	/// Native coverage and blending mode.
	ESurfaceBlend Blend;
	/// Use RGB as base color and uniform A as roughness.
	bool bLit;
	/// Render back faces.
	bool bTwoSided;
	/// Composite transparent surfaces before depth of field.
	bool bBeforeDOF;
	/// Multiply RGB and opacity by the particle color.
	bool bParticle;
	/// Apply the sample's alpha channel to coverage or opacity.
	bool bSampleAlpha;
	/// Use the user interface material domain.
	bool bUI;
	/// Sample a tangent-space normal map.
	bool bNormal = false;
	/// Read occlusion, roughness and metallic from RGB.
	bool bORM = false;
	/// The recipe reads at least the color texture.
	bool bHasTexture = true;
	/// Some emitters animate only alpha or only color.
	bool bParticleOpacity = bParticle;

	/** @brief Returns the occupied color, normal and mask slots.
	 * @return One bit per sampled role in shader binding order.
	 */
	constexpr uint8 TextureRoles() const
	{
		return uint8(bHasTexture) | (uint8(bNormal) << 1) | (uint8(bORM) << 2);
	}

	/** @brief Includes an optional texture generated by the host.
	 * @param Samplers Selected sampler and shader flags.
	 * @return Roles backed by physical texture bindings.
	 */
	constexpr uint8 ActiveRoles(uint32 Samplers) const
	{
		return TextureRoles() | (uint8(bool(Samplers & CoverageSampler)) << CoverageRole) |
		       (uint8(bool(Samplers & EmissionSampler)) << EmissionRole);
	}

	/** @brief Counts UV sets available across the recipe's shaders.
	 * @return Two for Slate font support, four for surface shaders.
	 */
	constexpr int32 UVChannelCount() const
	{
		return bUI ? UIUVChannels : MaxUVChannels;
	}

	/** @brief Tests whether the host can cook a SpeedTree variant.
	 * @return True for opaque and masked textured mesh recipes.
	 */
	constexpr bool SupportsSpeedTree() const
	{
		return bHasTexture && !bUI && !bParticle && !bParticleOpacity &&
		       (Blend == ESurfaceBlend::Opaque || Blend == ESurfaceBlend::Masked);
	}

	/** @brief Selects the lighting controls on a generated material.
	 * @return Vector bindings supported by this shader layout.
	 */
	constexpr uint64 LightingMask() const
	{
		const bool bTint = bHasTexture && !bUI && !bParticle && !bParticleOpacity;
		return (bLit ? 1ull << LitEmission : 0) | (bTint ? 1ull << TintSample : 0);
	}

	/** @brief Checks sample roles and the color lookup mode.
	 * @param Roles Selected sampler, vertex and render state flags.
	 * @return True if all requested slots belong to this recipe.
	 */
	constexpr bool SupportsBindings(uint16 Roles) const
	{
		return (!(Roles & AlphaToCoverage) || (!bUI && Blend == ESurfaceBlend::Masked)) &&
		       (!(Roles & CoverageSampler) || (bHasTexture && bSampleAlpha && Blend == ESurfaceBlend::Masked)) &&
		       (!(Roles & TreeSampler) || SupportsSpeedTree()) &&
		       (!(Roles & EmissionSampler) || (bHasTexture && !bUI && !bParticle && !bParticleOpacity)) &&
		       !(Roles & ~(ActiveRoles(Roles) | AtlasSampler | TreeSampler | CoverageSampler | AlphaToCoverage |
		                   EmissionSampler)) &&
		       (!(Roles & AtlasSampler) || (bHasTexture && !(Roles & 1)));
	}

	/** @brief Checks a physical shader after unused samples are removed.
	 * @param Roles Device sampler and shader flags.
	 * @return True if the host should cook this permutation.
	 */
	constexpr bool SupportsSamplerMask(uint16 Roles) const
	{
		if (Roles == TransformedSampler)
		{
			return bHasTexture || bLit || Blend == ESurfaceBlend::Masked;
		}
		// Unlit shaders need two colors only when the base sample
		// also supplies opacity or mask coverage.
		return SupportsBindings(Roles) &&
		       (!(Roles & EmissionSampler) || bLit || (bSampleAlpha && !(Roles & CoverageSampler)));
	}
};

/// Texture recipes distributed as uncooked materials in the plugin.
inline constexpr FTextureSurface TextureSurfaces[] = {
    {TEXT("/ModFramework/Portable/M_UMF_Lit.M_UMF_Lit"), ESurfaceBlend::Opaque, true, false, false, false, false,
     false},
    {TEXT("/ModFramework/Portable/M_UMF_Unlit.M_UMF_Unlit"), ESurfaceBlend::Opaque, false, false, false, false, false,
     false},
    {TEXT("/ModFramework/Portable/M_UMF_LitMaskAlpha.M_UMF_LitMaskAlpha"), ESurfaceBlend::Masked, true, false, false,
     false, true, false},
    {TEXT("/ModFramework/Portable/M_UMF_UnlitMaskAlpha.M_UMF_UnlitMaskAlpha"), ESurfaceBlend::Masked, false, false,
     false, false, true, false},
    {TEXT("/ModFramework/Portable/M_UMF_TranslucentAlphaPre.M_UMF_TranslucentAlphaPre"), ESurfaceBlend::Translucent,
     false, false, true, false, true, false},
    {TEXT("/ModFramework/Portable/M_UMF_TranslucentPre.M_UMF_TranslucentPre"), ESurfaceBlend::Translucent, false, false,
     true, false, false, false},
    {TEXT("/ModFramework/Portable/M_UMF_TranslucentFXAlphaPre.M_UMF_TranslucentFXAlphaPre"), ESurfaceBlend::Translucent,
     false, false, true, true, true, false},
    {TEXT("/ModFramework/Portable/M_UMF_TranslucentFXPre.M_UMF_TranslucentFXPre"), ESurfaceBlend::Translucent, false,
     false, true, true, false, false},
    {TEXT("/ModFramework/Portable/M_UMF_TranslucentAlpha.M_UMF_TranslucentAlpha"), ESurfaceBlend::Translucent, false,
     false, false, false, true, false},
    {TEXT("/ModFramework/Portable/M_UMF_Translucent.M_UMF_Translucent"), ESurfaceBlend::Translucent, false, false,
     false, false, false, false},
    {TEXT("/ModFramework/Portable/M_UMF_TranslucentFXAlpha.M_UMF_TranslucentFXAlpha"), ESurfaceBlend::Translucent,
     false, false, false, true, true, false},
    {TEXT("/ModFramework/Portable/M_UMF_TranslucentFX.M_UMF_TranslucentFX"), ESurfaceBlend::Translucent, false, false,
     false, true, false, false},
    {TEXT("/ModFramework/Portable/M_UMF_AdditiveAlphaPre.M_UMF_AdditiveAlphaPre"), ESurfaceBlend::Additive, false,
     false, true, false, true, false},
    {TEXT("/ModFramework/Portable/M_UMF_AdditivePre.M_UMF_AdditivePre"), ESurfaceBlend::Additive, false, false, true,
     false, false, false},
    {TEXT("/ModFramework/Portable/M_UMF_AdditiveFXAlphaPre.M_UMF_AdditiveFXAlphaPre"), ESurfaceBlend::Additive, false,
     false, true, true, true, false},
    {TEXT("/ModFramework/Portable/M_UMF_AdditiveFXPre.M_UMF_AdditiveFXPre"), ESurfaceBlend::Additive, false, false,
     true, true, false, false},
    {TEXT("/ModFramework/Portable/M_UMF_AdditiveAlpha.M_UMF_AdditiveAlpha"), ESurfaceBlend::Additive, false, false,
     false, false, true, false},
    {TEXT("/ModFramework/Portable/M_UMF_Additive.M_UMF_Additive"), ESurfaceBlend::Additive, false, false, false, false,
     false, false},
    {TEXT("/ModFramework/Portable/M_UMF_AdditiveFXAlpha.M_UMF_AdditiveFXAlpha"), ESurfaceBlend::Additive, false, false,
     false, true, true, false},
    {TEXT("/ModFramework/Portable/M_UMF_AdditiveFX.M_UMF_AdditiveFX"), ESurfaceBlend::Additive, false, false, false,
     true, false, false},
    {TEXT("/ModFramework/Portable/M_UMF_LitTwo.M_UMF_LitTwo"), ESurfaceBlend::Opaque, true, true, false, false, false,
     false},
    {TEXT("/ModFramework/Portable/M_UMF_UnlitTwo.M_UMF_UnlitTwo"), ESurfaceBlend::Opaque, false, true, false, false,
     false, false},
    {TEXT("/ModFramework/Portable/M_UMF_LitMaskAlphaTwo.M_UMF_LitMaskAlphaTwo"), ESurfaceBlend::Masked, true, true,
     false, false, true, false},
    {TEXT("/ModFramework/Portable/M_UMF_UnlitMaskAlphaTwo.M_UMF_UnlitMaskAlphaTwo"), ESurfaceBlend::Masked, false, true,
     false, false, true, false},
    {TEXT("/ModFramework/Portable/M_UMF_TranslucentAlphaPreTwo.M_UMF_TranslucentAlphaPreTwo"),
     ESurfaceBlend::Translucent, false, true, true, false, true, false},
    {TEXT("/ModFramework/Portable/M_UMF_TranslucentPreTwo.M_UMF_TranslucentPreTwo"), ESurfaceBlend::Translucent, false,
     true, true, false, false, false},
    {TEXT("/ModFramework/Portable/M_UMF_TranslucentFXAlphaPreTwo.M_UMF_TranslucentFXAlphaPreTwo"),
     ESurfaceBlend::Translucent, false, true, true, true, true, false},
    {TEXT("/ModFramework/Portable/M_UMF_TranslucentFXPreTwo.M_UMF_TranslucentFXPreTwo"), ESurfaceBlend::Translucent,
     false, true, true, true, false, false},
    {TEXT("/ModFramework/Portable/M_UMF_TranslucentAlphaTwo.M_UMF_TranslucentAlphaTwo"), ESurfaceBlend::Translucent,
     false, true, false, false, true, false},
    {TEXT("/ModFramework/Portable/M_UMF_TranslucentTwo.M_UMF_TranslucentTwo"), ESurfaceBlend::Translucent, false, true,
     false, false, false, false},
    {TEXT("/ModFramework/Portable/M_UMF_TranslucentFXAlphaTwo.M_UMF_TranslucentFXAlphaTwo"), ESurfaceBlend::Translucent,
     false, true, false, true, true, false},
    {TEXT("/ModFramework/Portable/M_UMF_TranslucentFXTwo.M_UMF_TranslucentFXTwo"), ESurfaceBlend::Translucent, false,
     true, false, true, false, false},
    {TEXT("/ModFramework/Portable/M_UMF_AdditiveAlphaPreTwo.M_UMF_AdditiveAlphaPreTwo"), ESurfaceBlend::Additive, false,
     true, true, false, true, false},
    {TEXT("/ModFramework/Portable/M_UMF_AdditivePreTwo.M_UMF_AdditivePreTwo"), ESurfaceBlend::Additive, false, true,
     true, false, false, false},
    {TEXT("/ModFramework/Portable/M_UMF_AdditiveFXAlphaPreTwo.M_UMF_AdditiveFXAlphaPreTwo"), ESurfaceBlend::Additive,
     false, true, true, true, true, false},
    {TEXT("/ModFramework/Portable/M_UMF_AdditiveFXPreTwo.M_UMF_AdditiveFXPreTwo"), ESurfaceBlend::Additive, false, true,
     true, true, false, false},
    {TEXT("/ModFramework/Portable/M_UMF_AdditiveAlphaTwo.M_UMF_AdditiveAlphaTwo"), ESurfaceBlend::Additive, false, true,
     false, false, true, false},
    {TEXT("/ModFramework/Portable/M_UMF_AdditiveTwo.M_UMF_AdditiveTwo"), ESurfaceBlend::Additive, false, true, false,
     false, false, false},
    {TEXT("/ModFramework/Portable/M_UMF_AdditiveFXAlphaTwo.M_UMF_AdditiveFXAlphaTwo"), ESurfaceBlend::Additive, false,
     true, false, true, true, false},
    {TEXT("/ModFramework/Portable/M_UMF_AdditiveFXTwo.M_UMF_AdditiveFXTwo"), ESurfaceBlend::Additive, false, true,
     false, true, false, false},
    {TEXT("/ModFramework/Portable/M_UMF_TranslucentAlphaUI.M_UMF_TranslucentAlphaUI"), ESurfaceBlend::Translucent,
     false, false, false, false, true, true},
    {TEXT("/ModFramework/Portable/M_UMF_UnlitMaskAlphaUI.M_UMF_UnlitMaskAlphaUI"), ESurfaceBlend::Masked, false, false,
     false, false, true, true},
    {TEXT("/ModFramework/Portable/M_UMF_LitN.M_UMF_LitN"), ESurfaceBlend::Opaque, true, false, false, false, false,
     false, true, false},
    {TEXT("/ModFramework/Portable/M_UMF_LitORM.M_UMF_LitORM"), ESurfaceBlend::Opaque, true, false, false, false, false,
     false, false, true},
    {TEXT("/ModFramework/Portable/M_UMF_LitNORM.M_UMF_LitNORM"), ESurfaceBlend::Opaque, true, false, false, false,
     false, false, true, true},
    {TEXT("/ModFramework/Portable/M_UMF_LitMaskAlphaN.M_UMF_LitMaskAlphaN"), ESurfaceBlend::Masked, true, false, false,
     false, true, false, true, false},
    {TEXT("/ModFramework/Portable/M_UMF_LitMaskAlphaORM.M_UMF_LitMaskAlphaORM"), ESurfaceBlend::Masked, true, false,
     false, false, true, false, false, true},
    {TEXT("/ModFramework/Portable/M_UMF_LitMaskAlphaNORM.M_UMF_LitMaskAlphaNORM"), ESurfaceBlend::Masked, true, false,
     false, false, true, false, true, true},
    {TEXT("/ModFramework/Portable/M_UMF_LitTwoN.M_UMF_LitTwoN"), ESurfaceBlend::Opaque, true, true, false, false, false,
     false, true, false},
    {TEXT("/ModFramework/Portable/M_UMF_LitTwoORM.M_UMF_LitTwoORM"), ESurfaceBlend::Opaque, true, true, false, false,
     false, false, false, true},
    {TEXT("/ModFramework/Portable/M_UMF_LitTwoNORM.M_UMF_LitTwoNORM"), ESurfaceBlend::Opaque, true, true, false, false,
     false, false, true, true},
    {TEXT("/ModFramework/Portable/M_UMF_LitMaskAlphaTwoN.M_UMF_LitMaskAlphaTwoN"), ESurfaceBlend::Masked, true, true,
     false, false, true, false, true, false},
    {TEXT("/ModFramework/Portable/M_UMF_LitMaskAlphaTwoORM.M_UMF_LitMaskAlphaTwoORM"), ESurfaceBlend::Masked, true,
     true, false, false, true, false, false, true},
    {TEXT("/ModFramework/Portable/M_UMF_LitMaskAlphaTwoNORM.M_UMF_LitMaskAlphaTwoNORM"), ESurfaceBlend::Masked, true,
     true, false, false, true, false, true, true},
    {TEXT("/ModFramework/Portable/M_UMF_SolidLit.M_UMF_SolidLit"), ESurfaceBlend::Opaque, true, false, false, false,
     false, false, false, false, false, false},
    {TEXT("/ModFramework/Portable/M_UMF_SolidUnlit.M_UMF_SolidUnlit"), ESurfaceBlend::Opaque, false, false, false,
     false, false, false, false, false, false, false},
    {TEXT("/ModFramework/Portable/M_UMF_SolidUnlitMask.M_UMF_SolidUnlitMask"), ESurfaceBlend::Masked, false, false,
     false, false, false, false, false, false, false, false},
    {TEXT("/ModFramework/Portable/M_UMF_SolidTranslucentPre.M_UMF_SolidTranslucentPre"), ESurfaceBlend::Translucent,
     false, false, true, false, false, false, false, false, false, false},
    {TEXT("/ModFramework/Portable/M_UMF_SolidTranslucentFadePre.M_UMF_SolidTranslucentFadePre"),
     ESurfaceBlend::Translucent, false, false, true, false, false, false, false, false, false, true},
    {TEXT("/ModFramework/Portable/M_UMF_SolidTranslucentRGBPre.M_UMF_SolidTranslucentRGBPre"),
     ESurfaceBlend::Translucent, false, false, true, true, false, false, false, false, false, false},
    {TEXT("/ModFramework/Portable/M_UMF_SolidTranslucentRGBFadePre.M_UMF_SolidTranslucentRGBFadePre"),
     ESurfaceBlend::Translucent, false, false, true, true, false, false, false, false, false, true},
    {TEXT("/ModFramework/Portable/M_UMF_SolidTranslucent.M_UMF_SolidTranslucent"), ESurfaceBlend::Translucent, false,
     false, false, false, false, false, false, false, false, false},
    {TEXT("/ModFramework/Portable/M_UMF_SolidTranslucentFade.M_UMF_SolidTranslucentFade"), ESurfaceBlend::Translucent,
     false, false, false, false, false, false, false, false, false, true},
    {TEXT("/ModFramework/Portable/M_UMF_SolidTranslucentRGB.M_UMF_SolidTranslucentRGB"), ESurfaceBlend::Translucent,
     false, false, false, true, false, false, false, false, false, false},
    {TEXT("/ModFramework/Portable/M_UMF_SolidTranslucentRGBFade.M_UMF_SolidTranslucentRGBFade"),
     ESurfaceBlend::Translucent, false, false, false, true, false, false, false, false, false, true},
    {TEXT("/ModFramework/Portable/M_UMF_SolidAdditivePre.M_UMF_SolidAdditivePre"), ESurfaceBlend::Additive, false,
     false, true, false, false, false, false, false, false, false},
    {TEXT("/ModFramework/Portable/M_UMF_SolidAdditiveFadePre.M_UMF_SolidAdditiveFadePre"), ESurfaceBlend::Additive,
     false, false, true, false, false, false, false, false, false, true},
    {TEXT("/ModFramework/Portable/M_UMF_SolidAdditiveRGBPre.M_UMF_SolidAdditiveRGBPre"), ESurfaceBlend::Additive, false,
     false, true, true, false, false, false, false, false, false},
    {TEXT("/ModFramework/Portable/M_UMF_SolidAdditiveRGBFadePre.M_UMF_SolidAdditiveRGBFadePre"),
     ESurfaceBlend::Additive, false, false, true, true, false, false, false, false, false, true},
    {TEXT("/ModFramework/Portable/M_UMF_SolidAdditive.M_UMF_SolidAdditive"), ESurfaceBlend::Additive, false, false,
     false, false, false, false, false, false, false, false},
    {TEXT("/ModFramework/Portable/M_UMF_SolidAdditiveFade.M_UMF_SolidAdditiveFade"), ESurfaceBlend::Additive, false,
     false, false, false, false, false, false, false, false, true},
    {TEXT("/ModFramework/Portable/M_UMF_SolidAdditiveRGB.M_UMF_SolidAdditiveRGB"), ESurfaceBlend::Additive, false,
     false, false, true, false, false, false, false, false, false},
    {TEXT("/ModFramework/Portable/M_UMF_SolidAdditiveRGBFade.M_UMF_SolidAdditiveRGBFade"), ESurfaceBlend::Additive,
     false, false, false, true, false, false, false, false, false, true},
    {TEXT("/ModFramework/Portable/M_UMF_SolidLitTwo.M_UMF_SolidLitTwo"), ESurfaceBlend::Opaque, true, true, false,
     false, false, false, false, false, false, false},
    {TEXT("/ModFramework/Portable/M_UMF_SolidUnlitTwo.M_UMF_SolidUnlitTwo"), ESurfaceBlend::Opaque, false, true, false,
     false, false, false, false, false, false, false},
    {TEXT("/ModFramework/Portable/M_UMF_SolidUnlitMaskTwo.M_UMF_SolidUnlitMaskTwo"), ESurfaceBlend::Masked, false, true,
     false, false, false, false, false, false, false, false},
    {TEXT("/ModFramework/Portable/M_UMF_SolidTranslucentPreTwo.M_UMF_SolidTranslucentPreTwo"),
     ESurfaceBlend::Translucent, false, true, true, false, false, false, false, false, false, false},
    {TEXT("/ModFramework/Portable/M_UMF_SolidTranslucentFadePreTwo.M_UMF_SolidTranslucentFadePreTwo"),
     ESurfaceBlend::Translucent, false, true, true, false, false, false, false, false, false, true},
    {TEXT("/ModFramework/Portable/M_UMF_SolidTranslucentRGBPreTwo.M_UMF_SolidTranslucentRGBPreTwo"),
     ESurfaceBlend::Translucent, false, true, true, true, false, false, false, false, false, false},
    {TEXT("/ModFramework/Portable/M_UMF_SolidTranslucentRGBFadePreTwo.M_UMF_SolidTranslucentRGBFadePreTwo"),
     ESurfaceBlend::Translucent, false, true, true, true, false, false, false, false, false, true},
    {TEXT("/ModFramework/Portable/M_UMF_SolidTranslucentTwo.M_UMF_SolidTranslucentTwo"), ESurfaceBlend::Translucent,
     false, true, false, false, false, false, false, false, false, false},
    {TEXT("/ModFramework/Portable/M_UMF_SolidTranslucentFadeTwo.M_UMF_SolidTranslucentFadeTwo"),
     ESurfaceBlend::Translucent, false, true, false, false, false, false, false, false, false, true},
    {TEXT("/ModFramework/Portable/M_UMF_SolidTranslucentRGBTwo.M_UMF_SolidTranslucentRGBTwo"),
     ESurfaceBlend::Translucent, false, true, false, true, false, false, false, false, false, false},
    {TEXT("/ModFramework/Portable/M_UMF_SolidTranslucentRGBFadeTwo.M_UMF_SolidTranslucentRGBFadeTwo"),
     ESurfaceBlend::Translucent, false, true, false, true, false, false, false, false, false, true},
    {TEXT("/ModFramework/Portable/M_UMF_SolidAdditivePreTwo.M_UMF_SolidAdditivePreTwo"), ESurfaceBlend::Additive, false,
     true, true, false, false, false, false, false, false, false},
    {TEXT("/ModFramework/Portable/M_UMF_SolidAdditiveFadePreTwo.M_UMF_SolidAdditiveFadePreTwo"),
     ESurfaceBlend::Additive, false, true, true, false, false, false, false, false, false, true},
    {TEXT("/ModFramework/Portable/M_UMF_SolidAdditiveRGBPreTwo.M_UMF_SolidAdditiveRGBPreTwo"), ESurfaceBlend::Additive,
     false, true, true, true, false, false, false, false, false, false},
    {TEXT("/ModFramework/Portable/M_UMF_SolidAdditiveRGBFadePreTwo.M_UMF_SolidAdditiveRGBFadePreTwo"),
     ESurfaceBlend::Additive, false, true, true, true, false, false, false, false, false, true},
    {TEXT("/ModFramework/Portable/M_UMF_SolidAdditiveTwo.M_UMF_SolidAdditiveTwo"), ESurfaceBlend::Additive, false, true,
     false, false, false, false, false, false, false, false},
    {TEXT("/ModFramework/Portable/M_UMF_SolidAdditiveFadeTwo.M_UMF_SolidAdditiveFadeTwo"), ESurfaceBlend::Additive,
     false, true, false, false, false, false, false, false, false, true},
    {TEXT("/ModFramework/Portable/M_UMF_SolidAdditiveRGBTwo.M_UMF_SolidAdditiveRGBTwo"), ESurfaceBlend::Additive, false,
     true, false, true, false, false, false, false, false, false},
    {TEXT("/ModFramework/Portable/M_UMF_SolidAdditiveRGBFadeTwo.M_UMF_SolidAdditiveRGBFadeTwo"),
     ESurfaceBlend::Additive, false, true, false, true, false, false, false, false, false, true},
    {TEXT("/ModFramework/Portable/M_UMF_SolidUnlitUI.M_UMF_SolidUnlitUI"), ESurfaceBlend::Opaque, false, false, false,
     false, false, true, false, false, false, false},
    {TEXT("/ModFramework/Portable/M_UMF_SolidTranslucentUI.M_UMF_SolidTranslucentUI"), ESurfaceBlend::Translucent,
     false, false, false, false, false, true, false, false, false, false},
    {TEXT("/ModFramework/Portable/M_UMF_SolidUnlitMaskUI.M_UMF_SolidUnlitMaskUI"), ESurfaceBlend::Masked, false, false,
     false, false, false, true, false, false, false, false},
};
static_assert(UE_ARRAY_COUNT(TextureSurfaces) <= MAX_uint8);

/** @brief Resolves one texture shader without accepting an input path.
 * @param Id One-based layout selector.
 * @return Installed recipe or null for an unknown selector.
 */
inline const FTextureSurface* TextureSurface(uint8 Id)
{
	return Id && Id <= UE_ARRAY_COUNT(TextureSurfaces) ? &TextureSurfaces[Id - 1] : nullptr;
}

/** @brief Selects a shader by its complete surface settings.
 * @param Requested Required render state, input roles and particle use.
 * @return One-based selector or zero if no cooked recipe matches.
 */
inline uint8 FindTextureSurface(const FTextureSurface& Requested)
{
	for (int32 I = 0; I < UE_ARRAY_COUNT(TextureSurfaces); ++I)
	{
		const auto& Item = TextureSurfaces[I];
		if (Item.Blend == Requested.Blend && Item.bLit == Requested.bLit && Item.bTwoSided == Requested.bTwoSided &&
		    Item.bBeforeDOF == Requested.bBeforeDOF && Item.bParticle == Requested.bParticle &&
		    Item.bParticleOpacity == Requested.bParticleOpacity && Item.bSampleAlpha == Requested.bSampleAlpha &&
		    Item.bUI == Requested.bUI && Item.bHasTexture == Requested.bHasTexture &&
		    Item.bNormal == Requested.bNormal && Item.bORM == Requested.bORM)
		{
			return uint8(I + 1);
		}
	}
	return 0;
}

/** @brief Selects a compatible blend and culling permutation.
 * @param Source Recipe supplying the material inputs.
 * @param Blend Effective blend mode after resolving instance overrides.
 * @param bTwoSided Effective culling mode.
 * @param Flags Blend inputs stored with the validated graph.
 * @return One-based recipe ID or zero when the inputs are incompatible.
 */
inline uint8 SurfacePermutation(const FTextureSurface& Source, ESurfaceBlend Blend, bool bTwoSided, uint32 Flags)
{
	const bool bBoth = (Flags & BlendInputs) != 0;
	if (!bBoth && UsesOpacity(Source.Blend) != UsesOpacity(Blend))
	{
		return 0;
	}
	if (bBoth && ((Source.bLit && !(Flags & LightingInputs)) || Source.bParticle || Source.bParticleOpacity ||
	              Source.bNormal || Source.bORM))
	{
		return 0;
	}

	FTextureSurface Requested = Source;
	Requested.bTwoSided = bTwoSided;
	Requested.Blend = Blend;
	if (!UsesOpacity(Blend))
	{
		Requested.bBeforeDOF = false;
		Requested.bSampleAlpha = Source.bHasTexture && Blend == ESurfaceBlend::Masked;
	}
	else if (bBoth)
	{
		Requested.bBeforeDOF = (Flags & OpacityBeforeDOF) != 0;
		Requested.bSampleAlpha = (Flags & OpacitySample) != 0;
	}
	return FindTextureSurface(Requested);
}

/** @brief Identifies a cooked shader owner by its full object path.
 * @param Path Absolute object path in the installed plugin.
 * @return One-based selector or zero for a different material.
 */
inline uint8 TextureSurfaceId(FStringView Path)
{
	for (int32 I = 0; I < UE_ARRAY_COUNT(TextureSurfaces); ++I)
	{
		if (Path.Equals(TextureSurfaces[I].Path, ESearchCase::IgnoreCase))
		{
			return uint8(I + 1);
		}
	}
	return 0;
}
} // namespace ModContent::SurfaceIR
