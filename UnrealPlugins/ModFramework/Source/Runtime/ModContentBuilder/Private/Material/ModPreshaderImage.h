// Copyright (c) 2026 Nelaric Contributors
/** @file ModPreshaderImage.h
 * @brief Captures UE uniform destinations and builds per-map bytecode.
 */
#pragma once

#include "Material/ModSurfaceProgram.h"
#include "MaterialShared.h"

/// Native material data owned by the active target.
namespace ModContent::MaterialMaps
{
struct FSurfaceLayout;

/// Name table index and UE internal number for an FScriptName patch.
struct FShaderNameToken
{
	/// Name pool index, shared by numbered forms of the same display name.
	int32 Index = INDEX_NONE;
	/// Internal UE number, zero for an unnumbered symbol.
	int32 Number = 0;
};

/// Positions in the installed shader's immutable memory image.
struct FPreshaderLayout
{
	/// Array of direct numeric parameter evaluations.
	int32 Direct = INDEX_NONE;
	/// Array of program ranges and output field ranges.
	int32 Headers = INDEX_NONE;
	/// Array of uniform buffer destinations.
	int32 Fields = INDEX_NONE;
	/// Byte array nested in the uniform expression set's preshader data.
	int32 Code = INDEX_NONE;
	/// Header for the template's numeric input table.
	int32 NumericHeader = INDEX_NONE;
	/// Start of the original numeric table within the image.
	int32 NumericStart = INDEX_NONE;
	/// Position of the script name within each numeric input record.
	int32 NameField = INDEX_NONE;
	/// Original script relocations, in numeric parameter order.
	TArray<FShaderNameToken> InputNames;
	/// Number of float4 registers in the preshader buffer.
	uint32 Registers = 0;
	/// Count of numeric parameters accessible to the program.
	int32 Parameters = 0;
	/// Host parameter index of the color input.
	int32 Vector = INDEX_NONE;
	/// Host parameter index of the lit roughness input.
	int32 Scalar = INDEX_NONE;
	/// Coordinate vector of a generated curve atlas sample.
	int32 AtlasVector = INDEX_NONE;
	/// Host indices for transforms, motion, loops and UV sources.
	int32 UVVectors[SurfaceIR::UVControlCount] = {INDEX_NONE, INDEX_NONE, INDEX_NONE, INDEX_NONE,
	                                              INDEX_NONE, INDEX_NONE, INDEX_NONE, INDEX_NONE,
	                                              INDEX_NONE, INDEX_NONE, INDEX_NONE, INDEX_NONE};

	/** @brief Captures only fields described by the target layout registry.
	 * @param Expressions Uniforms of the verified host shader.
	 * @param Numeric Numeric parameters from the same host shader.
	 * @param Image Base of the installed frozen object.
	 * @param Layout Captured surface and verified default locations.
	 * @post Unsupported maps retain their original binding behavior.
	 */
	void Capture(const FUniformExpressionSet& Expressions, TConstArrayView<FMaterialNumericParameterInfo> Numeric,
	             const uint8* Image, const FSurfaceLayout& Layout);

	/** @brief Checks whether a loader patch touches a relocated array.
	 * @param Offset Frozen offset of the patch.
	 * @param Size Width in bytes of the patch.
	 * @return True for any intersection with a protected header.
	 */
	bool Overlaps(int32 Offset, int32 Size) const;
};

/// Trusted UE preshader records for a single quality permutation.
struct FPreshaderImage
{
	/// Original host inputs followed by the authored numeric parameters.
	TArray<FMaterialNumericParameterInfo> Numeric;
	/// Additional bytes at the end of the host's default value array.
	TArray<uint8> Defaults;
	/// New program headers in target memory image layout.
	TArray<FMaterialUniformPreshaderHeader> Headers;
	/// Native uniform field descriptors, including preserved host outputs.
	TArray<FMaterialUniformPreshaderField> Fields;
	/// Operations evaluated by UE for each material instance.
	TArray<uint8> Code;

	/** @brief Compiles the graph for the host's actual output locations.
	 * @param Surface Validated portable expression graph.
	 * @param Target Device settings selected by the active RHI.
	 * @param Quality Quality branch selected by the material resource.
	 * @param Layout Target-specific array and parameter offsets.
	 * @param Image Original frozen object from the authenticated stream.
	 * @param Error Receives a diagnostic on failure.
	 * @return True if every required output can be produced.
	 */
	bool Prepare(const SurfaceIR::FProgram& Surface, const SurfaceIR::FTarget& Target, int32 Quality,
	             const FSurfaceLayout& Layout, const uint8* Image, FString& Error);

	/** @brief Counts the additional bytes occupied by this permutation.
	 * @param Start First available byte after numeric defaults.
	 * @return Byte count including any alignment padding.
	 */
	int64 Growth(int64 Start) const;

	/** @brief Appends the tables and redirects their frozen array headers.
	 * @param Image Writable copy including the reserved extra storage.
	 * @param Start First available byte after numeric defaults.
	 * @param Layout Array header offsets from the installed material.
	 * @pre Growth has been reserved without changing earlier offsets.
	 */
	void Write(uint8* Image, int32 Start, const FPreshaderLayout& Layout) const;
};
} // namespace ModContent::MaterialMaps
