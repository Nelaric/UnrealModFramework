// Copyright (c) 2026 Nelaric Contributors
/** @file ModSurfaceFunctions.h
 * @brief Resolves material function calls for the portable surface compiler.
 */
#pragma once

#include "Containers/StaticArray.h"
#include "CoreMinimal.h"
#include "Material/ModTextureSurfaces.h"
#include "MaterialExpressionIO.h"

class UMaterial;
class UMaterialExpression;
class UMaterialExpressionFunctionInput;
class UMaterialExpressionMaterialFunctionCall;
class UMaterialFunctionInterface;

/// Author-side lowering of material graphs to portable surface expressions.
namespace Mod::Editor::SurfaceCompilation
{
/// Uniform roots shared by all channels of one sample in a call.
struct FUVRoots
{
	/// XY scale and ZW offset applied before panning.
	int32 Transform = INDEX_NONE;
	/// XY velocity and clock flags, absent for fixed coordinates.
	TStaticArray<int32, ModContent::SurfaceIR::MaxUVPans> Motion{InPlace, INDEX_NONE};
	/// XY post-pan scale, Z period in seconds and W loop enable flag.
	TStaticArray<int32, ModContent::SurfaceIR::MaxUVPans> Settings{InPlace, INDEX_NONE};
	/// XY raw and ZW unmirrored weights for each coordinate set.
	TStaticArray<int32, ModContent::SurfaceIR::MaxUVChannels> Weights{InPlace, INDEX_NONE};

	/** @brief Checks whether two channels use identical UV expressions.
	 * @param Other Another channel of the same sample.
	 * @return True when all coordinate inputs agree.
	 */
	bool operator==(const FUVRoots& Other) const = default;
};

/// A single call with its own input bindings and cached numeric results.
struct FInvocation
{
	/// Enclosing graph that owns the actual argument pins.
	FInvocation* Caller = nullptr;
	/// Function defining this graph, absent at the material root.
	const UMaterialFunctionInterface* Function = nullptr;
	/// Expressions whose pins can be followed in this graph.
	TSet<const UMaterialExpression*> Members;
	/// Local numeric results, shared by the outputs of this call only.
	TMap<const UMaterialExpression*, int32> Indices;
	/// UV0 transforms shared by the output pins of a texture sample.
	TMap<const UMaterialExpression*, FUVRoots> UVRoots;
	/// Global sample IDs for atlas reads evaluated in this invocation.
	TMap<const UMaterialExpression*, uint16> AtlasSamples;
	/// Formal input to caller pin, including unconnected optional pins.
	TMap<const UMaterialExpressionFunctionInput*, const FExpressionInput*> Arguments;
	/// Stable frames for calls in this graph.
	TMap<const UMaterialExpressionMaterialFunctionCall*, TUniquePtr<FInvocation>> Calls;
};

/// Bounded traversal that leaves shared function definitions unchanged.
class FFunctionGraph
{
public:
	/** @brief Collects the material's expressions and cached functions.
	 * @param Material Owner of the root graph.
	 * @return False for stale dependencies or an invalid graph.
	 */
	bool Initialize(const UMaterial& Material);
	/** @brief Enters a call and follows one declared function output.
	 * @param Call Call expression in the current graph.
	 * @param Pin Output selection in the caller.
	 * @return The definition pin, or null for an invalid call.
	 */
	const FExpressionInput* Enter(const UMaterialExpressionMaterialFunctionCall& Call, const FExpressionInput& Pin);
	/** @brief Finds the argument or default for a function input.
	 * @param Input Formal parameter in the current function.
	 * @return Null on failure. An empty preview selects the numeric default.
	 */
	const FExpressionInput* Bind(const UMaterialExpressionFunctionInput& Input);
	/** @brief Checks that no unaccounted function dependency remains.
	 * @return Whether every cached dependency has been resolved by a call.
	 */
	bool Complete() const;

	/// The original graph, retained to check for unvisited top-level outputs.
	FInvocation Root;
	/// Set for a single pin traversal and restored on return to the caller.
	FInvocation* Current = &Root;

private:
	/** @brief Verifies the definition and links the pins for one call site.
	 * @param Call Expression referencing the function asset.
	 * @param Frame New frame owned by the current caller.
	 * @return Whether the function can safely be expanded.
	 */
	bool Link(const UMaterialExpressionMaterialFunctionCall& Call, FInvocation& Frame);

	/// Functions whose saved identities match the definitions.
	TSet<const UMaterialFunctionInterface*> Dependencies;
	/// Dependencies reached while lowering selected outputs.
	TSet<const UMaterialFunctionInterface*> Reached;
	/// Total expression budget, charged once per call site across all outputs.
	int32 Remaining = 0;
};
} // namespace Mod::Editor::SurfaceCompilation
