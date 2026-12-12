// Copyright (c) 2026 Nelaric Contributors
/** @file ModNiagaraCompiler.h
 * @brief Prepares Niagara VM bindings in migrated packages.
 */
#pragma once

#include "Containers/UnrealString.h"

class UPackage;
struct FObjectSaveContextData;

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
} // namespace Mod::Editor
