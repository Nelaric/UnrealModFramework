// Copyright (c) 2026 Nelaric Contributors
/** @file ModNiagaraProgram.h
 * @brief Identifies Niagara GPU programs without embedding shader code.
 */
#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "IO/IoHash.h"
#include "Misc/Guid.h"
#include "ModPortableContent.h"

class UObject;

/// Stable identities of Niagara scripts and their compute bindings.
namespace ModContent::NiagaraIR
{
/// A request for a matching program from a cooked host system.
struct FProgram
{
	/// Lowercase top-level system object path.
	FString Owner;
	/// Lowercase script path relative to the owning system.
	FString Script;
	/// Niagara's 20-byte graph compile hash.
	TArray<uint8> BaseHash;
	/// Version of the Niagara compiler used to build the program.
	FGuid CompilerVersion;
	/// Digest of ordered runtime parameter and simulation metadata.
	FIoHash Bindings;
};

/** @brief Decodes a bounded program selector without interning names.
 * @param Input Complete revision-one resource input.
 * @param Out Receives the checked fields only on success.
 * @return True for a canonical selector with valid identities.
 * @warning The caller must check the installed mount and asset registry
 * before resolving the selected host system.
 */
MODCONTENTFORMAT_API bool Decode(TConstArrayView<uint8> Input, FProgram& Out);

/// The Mod export can be renamed independently of the shader owner.
struct FImport
{
	/// Selector for an installed, cooked system.
	FProgram Host;
	/// Matching script in the migrated package for a renamed import.
	FProgram Local;
	/// Canonical host bytes borrowed from the original slot.
	TConstArrayView<uint8> Selector;
};

/** @brief Links equivalent scripts, retaining legacy selectors when possible.
 * @param Local Canonical program captured from the migrated export.
 * @param Host Canonical program from a matching installed system.
 * @param Out Receives the complete GPU resource slot.
 * @return True when compiler, graph and parameter layouts are identical.
 */
MODCONTENTFORMAT_API bool Link(TConstArrayView<uint8> Local, TConstArrayView<uint8> Host, FResourceSlot& Out);

/** @brief Resolves the host identity separately from local export paths.
 * @param Slot Complete GPU resource, including the source identity for v2.
 * @param Out Receives the checked selector and both program descriptions.
 * @return False on mismatched identities, invalid paths or trailing bytes.
 */
MODCONTENTFORMAT_API bool ReadImport(const FResourceSlot& Slot, FImport& Out);

/** @brief Encodes the GPU program of a loaded Niagara system.
 * @param System Persistent top-level asset owning ScriptObject.
 * @param ScriptObject Nested script with a completed GPU compilation.
 * @param Out Receives the canonical program selector on success.
 * @pre Call on the game thread after Niagara finishes compilation.
 * @return False on a missing field or incompatible script layout.
 * @details No Niagara module is loaded. The script must already have
 * runtime metadata in the reflected schema of the installed plugin.
 */
MODCONTENTFORMAT_API bool Capture(UObject& System, UObject& ScriptObject, TArray<uint8>& Out);
} // namespace ModContent::NiagaraIR
