// Copyright (c) 2026 Nelaric Contributors
/** @file ModPhysicsCompiler.h
 * @brief Exports body setups and navigation geometry without resolving game-
 * specific bulk payloads.
 */
#pragma once

#include "ModPortableContent.h"

/// Author-side portable resource compilers.
namespace Mod::Editor
{
/** @brief Compiles an engine collision object into tagged properties and a
 * portable shape description.
 * @param Object Fully loaded body setup or navigation collision in the
 * migrated package.
 * @param Properties Current export archive, responsible for names and object
 * fixups.
 * @param AddResource Appends the validated geometry slot to the export.
 * @param Error Receives the first unsupported type or geometry diagnostic.
 * @pre Called on the game thread during compilation of the migrated package.
 * @return False on an unsupported class, invalid source or archive error.
 * Discard partial output on failure.
 */
bool CompilePhysics(UObject& Object, FArchive& Properties, TFunctionRef<bool(ModContent::FResourceSlot&&)> AddResource,
                    FString& Error);
} // namespace Mod::Editor
