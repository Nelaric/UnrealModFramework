// Copyright (c) 2026 Nelaric Contributors
/** @file ModSkinLayout.h
 * @brief Target-dependent section layout for portable skeletal LODs.
 */
#pragma once

#include "ModContentBuilder.h"
#include "ModSkinInfluences.h"
#include "SkeletalMesh/ModSkeletalMeshFormat.h"

/// Geometry and deformation records share the same vertex remapping.
namespace ModContent::SkinLayout
{
/// Non-owning slice of a validated little-endian input record.
using FBytes = TConstArrayView<uint8>;

static_assert(FInfluencePolicy::Maximum == SkeletalMeshIR::MaxVertexInfluences);

/// Vertex rows contain a count byte and packed pairs of uint16 values.
struct FWeightTable
{
	FBytes Bytes;
	TArray<int32> Offsets;

	// Planning and emission must see identical rows. Fitting uses
	// caller storage only when an input actually exceeds the limit.
	FBytes Row(int32 Vertex, const FInfluencePolicy& Policy, FReducedWeights& Scratch) const
	{
		const int32 Offset = Offsets[Vertex];
		const int32 Count = Bytes[Offset];
		const int32 Keep = Policy.Retained(Count);
		if (Keep == Count)
		{
			return Bytes.Slice(Offset, 1 + 4 * Count);
		}
		Scratch.Reduce(Bytes.GetData() + Offset, Keep);
		return FBytes(Scratch.Bytes, 1 + 4 * Keep);
	}
};

/** @brief Reads a local bone ordinal without alignment assumptions.
 * @param Row Validated weight record including its count byte.
 * @param Influence Zero-based influence within the record.
 * @return Index in the original section's bone map.
 */
inline uint16 LocalBone(FBytes Row, int32 Influence)
{
	uint16 Bone;
	FMemory::Memcpy(&Bone, Row.GetData() + 1 + 4 * Influence, sizeof(Bone));
	return Bone;
}

/// Original section. Each cloth stream excludes its leading count.
struct FSourceSection
{
	SkeletalMeshIR::FSection Record;
	int32 FirstVertex = 0;
	int32 FirstIndex = 0;
	TArray<uint16> Bones;
	TArray<FBytes> Cloth;
};

/// A length-prefixed UTF-8 name and its global vertex weight rows.
struct FProfile
{
	FBytes Name;
	FWeightTable Weights;
};

/// Vertex attribute header with value count, followed by the float data.
struct FAttribute
{
	FBytes Header;
	int32 Components = 0;
	FBytes Values;
};

/// Input slices borrow the original slot until the layout has been written.
struct FSourceLod
{
	SkeletalMeshIR::FLod Record;
	FInfluencePolicy Influences;
	FBytes BoneLists;
	TArray<uint32> Indices;
	TArray<int32> ImportMap;
	TArray<FSourceSection> Sections;
	// Per vertex, section-local int32 indices without the count word.
	TArray<FBytes> Overlaps;
	// Per vertex, geometry up to but excluding the influence count.
	TArray<FBytes> Vertices;
	FWeightTable Weights;
	TArray<FProfile> Profiles;
	TArray<FAttribute> Attributes;
	// Per morph target, ordered deltas without the count word.
	TArray<FBytes> Morphs;
};

/// One draw range with ascending bone ordinals from the source section.
struct FPart
{
	int32 SourceSection = 0;
	int32 FirstVertex = 0;
	int32 FirstIndex = 0;
	int32 Vertices = 0;
	int32 Triangles = 0;
	TArray<uint16> Palette;
};

// The output-to-input map is also used by CPU morph target exports.
// Within each part, source vertices are unique and strictly increasing.
struct FRemap
{
	int32 OriginalVertices = 0;
	int32 OriginalSections = 0;
	TArray<int32> SourceVertices;
	TArray<FPart> Parts;
};

/// Indices address the global output vertices, including shared seam copies.
struct FLayout
{
	FRemap Remap;
	TArray<uint32> Indices;
};

/** @brief Reads one level and its deformation data.
 * @param[in,out] Reader Cursor at the LOD header in the full mesh slot.
 * @param Input Bytes backing the cursor and all returned views.
 * @param Mesh Validated mesh descriptor.
 * @param[out] Lod Receives the geometry and deformation records.
 * @return True when the cursor is at the next LOD or Nanite data.
 */
bool ReadLod(FArchive& Reader, FBytes Input, const SkeletalMeshIR::FHeader& Mesh, FSourceLod& Lod);

/** @brief Builds draw ranges covering all weight profiles.
 * @param Lod Validated source geometry.
 * @param Limit Maximum distinct bones per draw.
 * @param[out] Layout Draw ranges and vertex remapping.
 * @param IsCancelled Signals cancellation or timeout.
 * @param[out] Error Diagnostic when the target cannot fit a draw.
 * @return True when the output preserves every triangle in source order.
 */
bool PlanLod(const FSourceLod& Lod, int32 Limit, FLayout& Layout, TFunctionRef<bool()> IsCancelled, FString& Error);

/** @brief Writes a remapped LOD through its last vertex attribute.
 * @param[in,out] Writer Bounded destination archive.
 * @param Mesh Validated mesh header.
 * @param Lod Source geometry and deformation records.
 * @param Layout Target sections and vertex remapping.
 * @param IsCancelled Signals cancellation or timeout.
 * @return True when the stream is ready for the morph records.
 */
bool WriteGeometry(FArchive& Writer, const SkeletalMeshIR::FHeader& Mesh, const FSourceLod& Lod, const FLayout& Layout,
                   TFunctionRef<bool()> IsCancelled);

/** @brief Writes morphs with target vertex indices.
 * @param[in,out] Writer Bounded destination archive.
 * @param Lod Source geometry and morph deltas.
 * @param Remap Target section and vertex correspondence.
 * @param IsCancelled Signals cancellation or timeout.
 * @return True if every delta reached all copies of its source vertex.
 */
bool WriteMorphs(FArchive& Writer, const FSourceLod& Lod, const FRemap& Remap, TFunctionRef<bool()> IsCancelled);

/** @brief Updates CPU morph data for the mesh's new draw ranges.
 * @param[in,out] Package Materialization copy containing the mesh exports.
 * @param Owner One-based export index of the mesh.
 * @param Lods Per-level remaps, with empty parts for untouched levels.
 * @param IsCancelled Signals cancellation or timeout.
 * @param[out] Error Diagnostic on failure.
 * @return True when all dependent morph exports have valid indices.
 */
bool RemapMorphExports(FPortablePackage& Package, int32 Owner, TConstArrayView<FRemap> Lods,
                       TFunctionRef<bool()> IsCancelled, FString& Error);

/** @brief Fits vertex weights and bone palettes to the active renderer.
 * @param[in,out] Package Validated package copy for native materialization.
 * @param Profile Device capabilities used by the native builders.
 * @param IsCancelled Signals cancellation or timeout.
 * @param[out] Error Diagnostic on failure.
 * @return True when all skeletal slots fit the target bone limit.
 * @post Discard the package copy on failure.
 */
bool FitSkinLayout(FPortablePackage& Package, const FModPlatformProfile& Profile, TFunctionRef<bool()> IsCancelled,
                   FString& Error);
} // namespace ModContent::SkinLayout
