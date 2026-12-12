// Copyright (c) 2026 Nelaric Contributors
/** @file ModMaterialShaderMap.h
 * @brief Host shader identities and the target's cooked resource stream.
 */
#pragma once

#include "Material/ModSurfaceProgram.h"
#include "MaterialShared.h"

/// Trusted shader objects from the running engine.
namespace ModContent::MaterialMaps
{
/** @brief Binding layout of one authenticated native shader image.
 * @details Workers receive offsets and copies of the original values.
 */
struct FSurfaceLayout
{
	/// Interface established from the installed material on the host.
	SurfaceIR::EKind Kind = SurfaceIR::EKind::Lit;
	/// Hash of the original cooked material map.
	FSHAHash Identity;
	/// Captured feature level of this permutation.
	ERHIFeatureLevel::Type Feature = ERHIFeatureLevel::Num;
	/// Quality encoded by the host. Num denotes the shared permutation.
	EMaterialQualityLevel::Type Quality = EMaterialQualityLevel::Num;
	/// Byte count of the original frozen object. Zero disables specialization.
	int32 ImageSize = 0;
	/// Start of this complete native resource within the host stream.
	int32 Start = INDEX_NONE;
	/// Native resource size including its code or library reference.
	int32 Length = 0;
	/// Position of the serialized quality in this map's native ID.
	int32 QualityOffset = INDEX_NONE;
	/// Location of the map ID in the selected output stream.
	int32 IdentityOffset = INDEX_NONE;
	/// Location of the frozen object in the selected output stream.
	int32 ImageOffset = INDEX_NONE;
	/// Location of the frozen default value array in the image.
	int32 DefaultsHeader = INDEX_NONE;
	/// Original numeric default storage, possibly shared with other data.
	int32 DefaultsStart = INDEX_NONE;
	/// Validated length of the numeric default array.
	int32 DefaultsSize = 0;
	/// Offset of Color's default index within the frozen image.
	int32 ColorIndex = INDEX_NONE;
	/// Offset of Roughness's default index when present.
	int32 RoughnessIndex = INDEX_NONE;
	/// Byte offset of the global color inside the frozen object.
	int32 ColorOffset = INDEX_NONE;
	/// Byte offset of roughness inside the frozen object.
	int32 RoughnessOffset = INDEX_NONE;
	/// Location of the read-only sampled texture index in the image.
	int32 TextureIndexOffset = INDEX_NONE;
	/// Location of the corresponding native sampler source.
	int32 SamplerOffset = INDEX_NONE;
	/// Four original float components in UE memory image order.
	FLinearColor Color = FLinearColor::Black;
	/// Original scalar default.
	float Roughness = 0;

	/** @brief Checks the native ID and both defaults against the host.
	 * @param Bytes Stream containing this selected variant.
	 * @return True if every write fits and matches the captured layout.
	 */
	bool Matches(TConstArrayView<uint8> Bytes) const;

	/** @brief Tests a relocation against the validated binding fields.
	 * @param Offset Offset in the frozen object.
	 * @param Size Byte count of the relocation.
	 * @return True if a relocation overlaps a protected field.
	 */
	bool Overlaps(int32 Offset, int32 Size) const;
};

/// One complete native permutation for the active feature level.
struct FVariant
{
	/// Retains both the uniform layout and the shader resource.
	TRefCountPtr<FMaterialShaderMap> Map;
	/// Present only for games that keep shader code inside the package.
	const FShaderMapResourceCode* InlineCode = nullptr;
	/// Library identity of all shaders in native resource order.
	FSHAHash CodeHash;
	/// Optional specialization data for the built-in surface shader.
	FSurfaceLayout Surface;
};

/// One host template and its validated shader data for the active RHI.
struct FProgram
{
	/// Canonical runtime binding sequence exported by the same SDK.
	TArray<uint8> Bindings;
	/// Ordered by quality, with the universal map last when present.
	TArray<FVariant> Variants;
	/// Package and export names captured from the loaded host object.
	FName PackageName;
	/// Top-level material export within PackageName.
	FName AssetName;
	/// Base materials serialize a trailing Nanite usage flag.
	bool bBaseMaterial = false;
	/// End of the shared native name table in the selected stream.
	int32 NameEnd = 0;
	/// Resource bytes selected on a worker before any cache lookup.
	TArray<uint8> Stream;
};

/** @brief Snapshots a surface shader's native bindings.
 * @param Resource Installed host resource on the game thread.
 * @param Variant Retained shader map matching the resource.
 * @param Kind Binding contract identified by the host asset path.
 * @pre The caller has established the host material's identity.
 * @failure An unsupported layout can still be used as an exact import.
 */
void CaptureSurfaceLayout(FMaterialResource& Resource, FVariant& Variant, SurfaceIR::EKind Kind);

/** @brief Specializes uniform defaults in a copy of a native stream.
 * @param TemplateProgram Selected and authenticated host shader variants.
 * @param Surface Decoded portable expressions and template bindings.
 * @param Slot Original portable input used to derive an independent ID.
 * @param FeatureLevel Active target feature level.
 * @param QualityLevel Active target quality for universal variants.
 * @param Out Receives only the complete specialized stream.
 * @param Error Receives a diagnostic on failure.
 * @pre All native offsets were captured from the trusted host.
 * @return True if each requested permutation could be specialized.
 */
bool SpecializeSurface(const FProgram& TemplateProgram, const SurfaceIR::FProgram& Surface, const FResourceSlot& Slot,
                       FStringView FeatureLevel, int32 QualityLevel, TArray<uint8>& Out, FString& Error);

/** @brief Computes the native resource hash, including shader order.
 * @param Resource Resident library or inline shader resources.
 * @pre The owning host library is open and its table is stable.
 * @return A zero digest for an empty or excessive shader table.
 */
FSHAHash OrderedCodeHash(FShaderMapResource& Resource);

/** @brief Copies matching cooked variants without refreezing shaders.
 * @param Program Identity captured from an approved host material.
 * @param Platform Name of the target shader platform.
 * @param IsCancelled Reports cancellation or deadline expiry.
 * @param Error Receives the first reason the host bytes cannot be used.
 * @pre A worker owns Program and its captured maps are still retained.
 * @validation Checks the export, native name table, resource offsets,
 * frozen layout, shader identity, code and platform before publication.
 * @return True when Program.Stream contains the complete native block.
 * @failure No partial stream can be published.
 */
bool SelectCookedShaderMaps(FProgram& Program, FName Platform, TFunctionRef<bool()> IsCancelled, FString& Error);
} // namespace ModContent::MaterialMaps
