// Copyright (c) 2026 Nelaric Contributors
/** @file ModMaterialShaderMap.h
 * @brief Native shader map inputs retained across resource preparation.
 */
#pragma once

#include "MaterialShared.h"

/// Trusted shader objects from the running engine.
namespace ModContent::MaterialMaps
{
/// One complete native permutation for the active feature level.
struct FVariant
{
	/// Retains both the uniform layout and the shader resource.
	TRefCountPtr<FMaterialShaderMap> Map;
	/// Present only for games that keep shader code inside the package.
	const FShaderMapResourceCode* InlineCode = nullptr;
	/// Library identity of all shaders in native resource order.
	FSHAHash CodeHash;
};

/// One host template and all quality permutations available on this RHI.
struct FProgram
{
	/// Canonical runtime binding sequence exported by the same SDK.
	TArray<uint8> Bindings;
	/// Ordered by quality, with the universal map last when present.
	TArray<FVariant> Variants;
	/// Base materials serialize a trailing Nanite usage flag.
	bool bBaseMaterial = false;
};

/** @brief Computes the native resource hash, including shader order.
 * @param Resource Resident library or inline shader resources.
 * @pre The owning host library is open and its table is stable.
 * @return A zero digest for an empty or excessive shader table.
 */
FSHAHash OrderedCodeHash(FShaderMapResource& Resource);

/** @brief Freezes the target's material resources into package format.
 * @param Program Host-owned bindings and shader maps.
 * @param Platform Shader platform name for all these maps.
 * @param bForceNanite Target override for base material mesh use.
 * @param Out Destination with no preexisting data.
 * @param Error Diagnostic on failure.
 * @pre The selected host maps are cooked, immutable and retained.
 * @validation Confirms the layout, code hashes, shared library and
 * native data limits before publishing the resource span.
 * @return False when any quality permutation cannot be written.
 * @failure Discard all partially written output.
 */
bool WriteShaderMaps(const FProgram& Program, FName Platform, bool bForceNanite, TArray<uint8>& Out, FString& Error);
} // namespace ModContent::MaterialMaps
