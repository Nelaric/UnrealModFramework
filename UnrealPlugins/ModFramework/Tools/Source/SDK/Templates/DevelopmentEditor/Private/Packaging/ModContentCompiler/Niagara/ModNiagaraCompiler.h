// Copyright (c) 2026 Nelaric Contributors
/** @file ModNiagaraCompiler.h
 * @brief Prepares Niagara VM bindings in migrated packages.
 */
#pragma once

#include "AssetRegistry/AssetData.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UObject;
class UPackage;
struct FObjectSaveContextData;

namespace ModContent
{
struct FResourceSlot;
}

/// Author-side preparation of portable runtime exports.
namespace Mod::Editor
{
/** @brief Finalizes Niagara execution stores before symbol discovery.
 * @param Package Fully loaded, temporary Mod package.
 * @param Context Game serialization context used by the portable archive.
 * @param Error Receives a diagnostic identifying the first invalid script.
 * @pre Call on the game thread before collecting runtime references.
 * @return True if no preparation is required or all stores are ready.
 * @sideeffects Runs public save hooks on migrated Niagara objects only.
 * @failure Discard the temporary package. No source asset is saved.
 */
bool PrepareNiagaraPackage(UPackage& Package, FObjectSaveContextData& Context, FString& Error);

/// Per-package inventory shared by the emitter scripts of a system.
struct FNiagaraTemplates
{
	/// Candidate list has been initialized, even if the registry was empty.
	bool bDiscovered = false;
	/// Installed GPU templates included in portable cooks.
	TArray<FAssetData> Shared;
	/// Runtime candidates already subject to their own cook rules.
	TArray<FAssetData> Other;
	/// Finish VM compilation at most once per live template object.
	TSet<TWeakObjectPtr<UObject>> Prepared;
};

/** @brief Looks up the exact host program required by a GPU script.
 * @param Templates Transient lookup state owned by this package.
 * @param Object Export just serialized by the portable archive.
 * @param Slot Receives the program selector for an active GPU script.
 * @param bRequiresProgram True if the GPU stream needs a resource slot.
 * @param Error Receives the first missing or incompatible binding.
 * @pre PrepareNiagaraPackage has completed on the game thread.
 * @return True for an exact match or an export with no GPU stream.
 * @sideeffects May load and finish compilation of installed templates.
 */
bool CompileNiagaraProgram(FNiagaraTemplates& Templates, UObject& Object, ModContent::FResourceSlot& Slot,
                           bool& bRequiresProgram, FString& Error);
} // namespace Mod::Editor
