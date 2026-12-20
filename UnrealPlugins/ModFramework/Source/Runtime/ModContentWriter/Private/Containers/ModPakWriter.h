// Copyright (c) 2026 Nelaric Contributors
/** @file ModPakWriter.h
 * @brief ModContentWriter's native Pak container output for offline Mods.
 */
#pragma once

#include "CoreMinimal.h"

/// Native asset preparation before a Mod is mounted.
namespace ModContent
{
/// A generated package file, shader file or registry in the plugin tree.
struct FPakInput
{
	/// Case-preserving, slash-separated path relative to the plugin root.
	FString RelativePath;
	/// Borrowed uncompressed bytes, valid until WriteModPak returns.
	TConstArrayView<uint8> Bytes;
};

/** @brief Writes an uncompressed Pak with a complete filename index.
 * @param Output Empty binary archive owned and closed by the caller.
 * @param PluginRoot Build-relative Project/Plugins/Mod_GUID directory.
 * @param Files One AssetRegistry.bin and optional Content/ files.
 * @param Error Receives a diagnostic on failure.
 * @pre The linker has validated the file contents for this Mod. Inputs
 * must remain immutable and must not alias the output storage.
 * @validation Checks paths, uniqueness, sizes and archive writes.
 * The complete Pak must fit in 1 GiB. The registry is limited to 64 MiB.
 * @failure Discard any partial output. No files are published or mounted.
 * @return True when the unsigned Pak has been serialized successfully.
 */
bool WriteModPak(FArchive& Output, const FString& PluginRoot, TConstArrayView<FPakInput> Files, FString& Error);
} // namespace ModContent
