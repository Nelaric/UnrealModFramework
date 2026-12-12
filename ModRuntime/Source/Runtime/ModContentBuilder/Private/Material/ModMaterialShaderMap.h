// Copyright (c) 2026 Nelaric Contributors
/** @file ModMaterialShaderMap.h
 * @brief Host shader identities and the target's cooked resource stream.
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
	/// Resource bytes selected on a worker before any cache lookup.
	TArray<uint8> Stream;
};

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
