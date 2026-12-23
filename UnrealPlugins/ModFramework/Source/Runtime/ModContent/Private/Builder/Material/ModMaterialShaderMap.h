// Copyright (c) 2026 Nelaric Contributors
/** @file ModMaterialShaderMap.h
 * @brief Host shader identities and the target's cooked resource stream.
 */
#pragma once

#include "Material/ModSurfaceProgram.h"
#include "MaterialShared.h"
#include "ModPreshaderImage.h"

/// Trusted shader objects from the running engine.
namespace ModContent::MaterialMaps
{
/** @brief Script name in the verified material parameter table.
 * @details Group and member offsets are relative to the end of the
 * frozen image so appending private defaults cannot invalidate them.
 */
struct FSurfaceNamePatch
{
	/// Index of the associated field in the surface program.
	enum ERole : int32
	{
		/// Base or emissive color, including the additive tint's opacity.
		Vector,
		/// Perceptual roughness.
		Scalar,
		/// Direct or tinted 2D sample.
		Sample,
		/// Tangent-space normal texture.
		Normal,
		/// Packed occlusion, roughness and metallic texture.
		Masks,
		/// Independent linear opacity mask texture.
		Coverage,
		/// Independent emissive color texture.
		Emission,
		/// Number of recognized shader inputs.
		RoleCount
	};

	/** @brief Identifies the texture field in the installed shader.
	 * @param Kind Interface of the authenticated host material.
	 * @return Global sample name before any portable renaming.
	 */
	static constexpr const TCHAR* SampleName(SurfaceIR::EKind Kind)
	{
		return Kind == SurfaceIR::EKind::AdditiveTexture ? TEXT("LinearColor") : TEXT("Texture");
	}

	/// Offset of the native FScriptName within the image.
	int32 Field = INDEX_NONE;
	/// Start of this script name group in the relocation stream.
	int32 Group = INDEX_NONE;
	/// Offset of the member that patches the captured field.
	int32 Member = INDEX_NONE;
	/// Original template name table index.
	int32 NameIndex = INDEX_NONE;
	/// Original number of members sharing this name.
	int32 Count = 0;
};

/// Largest supported number of entries in a material's name table.
inline constexpr int32 MaxShaderNames = 1024 * 1024;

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
	struct FTextureLocation
	{
		/// Original index in the shader owner's texture array.
		int32 Index = INDEX_NONE;
		/// Checked byte position of the index in the frozen image.
		int32 Field = INDEX_NONE;
		/// Position of the immutable sampler source.
		int32 Sampler = INDEX_NONE;
	};
	/// Sampler, vertex and alpha-to-coverage state in this shader.
	uint16 SamplerMask = 0;
	/// Color, tangent normal and packed mask locations, in that order.
	FTextureLocation Textures[SurfaceIR::TextureRoleCount];
	/// Optional uniform program locations for indirect parameters.
	FPreshaderLayout Preshaders;
	/// Shader input fields and the groups that populate their names.
	FSurfaceNamePatch Names[FSurfaceNamePatch::RoleCount];
	/// Dependency, patch and shader platform name indices after the frozen image.
	TArray<int32> NameOffsets;
	/// Position of the group count relative to the end of the image.
	int32 ScriptCountOffset = INDEX_NONE;
	/// End of script name patches relative to the end of the image.
	int32 ScriptEndOffset = INDEX_NONE;
	/// Original script name group count.
	int32 ScriptCount = 0;
	/// False for ambiguous name relocations on a shared shader.
	bool bCanRename = true;
	/// Four original float components in UE memory image order.
	FLinearColor Color = FLinearColor::Black;
	/// Original scalar default.
	float Roughness = 0;

	/** @brief Checks the native ID, defaults and sampler against the host.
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
	/// Number of preserved entries preceding any custom names.
	int32 NameCount = 0;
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
 * @param Templates Host shaders by quality, with the universal owner last.
 * @param Surface Decoded portable expressions and template bindings.
 * @param Slot Original portable input used to derive an independent ID.
 * @param Target Host feature level and rendering path settings.
 * @param QualityLevel Active target quality for universal variants.
 * @param Out Receives only the complete specialized stream.
 * @param Error Receives a diagnostic on failure.
 * @pre All native offsets were captured from the trusted host.
 * @return True if each requested permutation could be specialized.
 */
bool SpecializeSurface(TConstArrayView<const FProgram*> Templates, const SurfaceIR::FProgram& Surface,
                       const FResourceSlot& Slot, const SurfaceIR::FTarget& Target, int32 QualityLevel,
                       TArray<uint8>& Out, FString& Error);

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
