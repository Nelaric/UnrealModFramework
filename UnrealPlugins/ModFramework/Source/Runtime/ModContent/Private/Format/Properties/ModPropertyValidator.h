// Copyright (c) 2026 Nelaric Contributors
/** @file ModPropertyValidator.h
 * @brief Validates tagged properties before native package materialization.
 */
#pragma once

#include "Material/ModTextureSurfaces.h"
#include "ModPortableContent.h"

/// Structural checks used by the portable encoder and decoder.
namespace ModContent
{
/// A top-level property value borrowing immutable package and export data.
struct FPropertySpan
{
	/// Plain field name, without the numerical suffix.
	FStringView Name;
	/// Property type at the root of the UE type name.
	FStringView Type;
	/// First type argument without a numeric suffix, if present.
	FStringView Parameter;
	/// Internal FName number, zero for a name without a suffix.
	int32 Number = 0;
	/// Zero-based index within a fixed-size property array.
	int32 ArrayIndex = 0;
	/// Start of the value in the export's portable bytes.
	int32 Offset = 0;
	/// Stored length before expanding per-platform resource markers.
	int32 Size = 0;
	/// Root bool value carried in the tag instead of the data span.
	bool bBoolValue = false;
	/// A delta-tracking tag that intentionally has no serialized value.
	bool bSkipped = false;
	/// Value fixups, with offsets relative to the start of the export.
	TConstArrayView<FRelocation> Relocations;
	/// Struct type of an array element, empty for other property types.
	FStringView ElementStruct;

	/// Position of the tag's expanded byte count in the portable export.
	int32 SizeOffset = 0;
};

/// One material in a potential chain of static surface overrides.
struct FSurfaceBinding
{
	/// Parent package index, zero for the base material.
	int32 Parent = 0;
	/// Authenticated resource marker, null when the instance inherits its shader.
	const FResourceSlot* Slot = nullptr;
	/// Library selector supplied by the base material.
	uint8 Recipe = 0;
	/// Whether the base supplies a separate opacity input for transparency.
	bool bHasBlendInputs = false;
	/// Whether the base supplies independent lit and unlit inputs.
	bool bHasLightingInputs = false;
	/// Whether this instance selects a shading model.
	bool bOverrideShading = false;
	/// The native override struct defaults to Default Lit.
	bool bLit = true;
	/// Whether this instance changes the blend mode.
	bool bOverrideBlend = false;
	/// Omitted blend values use the native override struct default.
	SurfaceIR::ESurfaceBlend Blend = SurfaceIR::ESurfaceBlend::Opaque;
	/// Whether this instance supplies the threshold.
	bool bOverrideClip = false;
	/// Whether this instance supplies the culling mode.
	bool bOverrideTwoSided = false;
	/// Default from FMaterialInstanceBasePropertyOverrides in UE 5.6.
	float Clip = 0.333333f;
	/// False when the instance omits the TwoSided value tag.
	bool bTwoSided = false;
};

/** @brief Inspects the tagged region of a single export.
 * @param Package Owner of the export's symbols.
 * @param Object Export to inspect without resolving live objects.
 * @param Out Top-level value spans borrowing the input on success.
 * @param Error Diagnostic on failure.
 * @param Binding Receives the candidate surface binding, when requested.
 * @pre Graph validation has checked all indices and relocation bounds.
 * @validation Checks tag framing, type trees, extents, fixups and the
 * supported value encodings. Native payloads need their class adapters.
 * @return True on success. Discard the output on failure.
 */
bool InspectProperties(const FPortablePackage& Package, const FPortableExport& Object, TArray<FPropertySpan>& Out,
                       FString& Error, FSurfaceBinding* Binding = nullptr);

/** @brief Checks every tagged stream and its resource layout constraints.
 * @param Content Graph whose symbol and relocation checks have succeeded.
 * @param Error Receives a diagnostic including the owning export.
 * @pre The graphs and all indices are structurally valid.
 * @return False when a property or resource binding is invalid.
 */
bool ValidateProperties(const FPortableContent& Content, FString& Error);
} // namespace ModContent
