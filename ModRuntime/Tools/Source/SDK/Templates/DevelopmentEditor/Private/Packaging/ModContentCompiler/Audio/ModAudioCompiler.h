// Copyright (c) 2026 Nelaric Contributors
/** @file ModAudioCompiler.h
 * @brief Collects platform-independent SoundWave samples in the author
 * editor.
 */
#pragma once

#include "ModPortableContent.h"

/// Editor asset compilers operating on the migrated Mod namespace.
namespace Mod::Editor
{
/** @brief Serializes a SoundWave's ordinary properties and captures its
 * imported samples in one resource.
 * @param Object Fully loaded migrated asset on the game thread.
 * @param Properties Portable archive receiving the SoundBase stream.
 * @param AddResource Inserts one slot marker at the current archive position.
 * @param Error Receives a diagnostic on failure.
 * @return True when the complete wave was accepted. Discard partial object
 * data on failure.
 */
bool CompileAudio(UObject& Object, FArchive& Properties, TFunctionRef<bool(ModContent::FResourceSlot&&)> AddResource,
                  FString& Error);
} // namespace Mod::Editor
