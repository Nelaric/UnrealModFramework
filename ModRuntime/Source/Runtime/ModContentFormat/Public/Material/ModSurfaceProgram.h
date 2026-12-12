// Copyright (c) 2026 Nelaric Contributors
/** @file ModSurfaceProgram.h
 * @brief Describes portable, uniform inputs to an opaque lit surface.
 * @details The host supplies the complete shader program. The archive
 * contains a symbolic template identity and bounded arithmetic on
 * constants, including branches for other feature and quality levels.
 */
#pragma once

#include "ModPortableContent.h"

/// Platform-independent surface expressions shared by SDK and host.
namespace ModContent::SurfaceIR
{
/// Protocol revision for a Material slot carrying surface expressions.
inline constexpr uint32 Version = 3;

/// Exact UE 5.6 asset providing the two uniform bindings.
inline constexpr TCHAR TemplatePath[] = TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial");

/// Maximum number of expressions, including implicit constants.
inline constexpr int32 MaxNodes = 256;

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
	Quality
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
};

/// A base material with one fixed shader interface.
struct FProgram
{
	/// Canonical v2 identity of the installed template material.
	TArray<uint8> Template;
	/// Expressions shared by the two surface outputs.
	TArray<FNode> Nodes;
	/// Index of the linear base color.
	int32 Color = INDEX_NONE;
	/// Index of the scalar perceptual roughness.
	int32 Roughness = INDEX_NONE;
};

/// Results for a single device and quality level.
struct FValues
{
	/// Linear color before lighting.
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

/** @brief Specializes a surface for a host shader permutation.
 * @param Program Decoded expression sequence.
 * @param FeatureLevel Active feature level name.
 * @param QualityLevel UE quality index or four for the default branch.
 * @param Out Receives the selected linear color and roughness.
 * @param Error Receives a diagnostic on failure.
 * @return False for invalid input or an unsupported device selector.
 */
MODCONTENTFORMAT_API bool Evaluate(const FProgram& Program, FStringView FeatureLevel, int32 QualityLevel, FValues& Out,
                                   FString& Error);
} // namespace ModContent::SurfaceIR
