// Copyright (c) 2026 Nelaric Contributors
/** @file ModPortableArchive.h
 * @brief Captures relocatable runtime exports from a migrated package.
 * @details The SDK's versioned engine contract defines the binary layouts
 * of properties and scripts.
 */
#pragma once

#include "ModPortableContent.h"

class UPackage;

/// Author-side compilation after package namespace migration.
namespace Mod::Editor
{
/** @brief Serializes a runtime object graph and gathers resource inputs.
 * @param Package Fully loaded uncooked package in its final Mod namespace.
 * @param Out Receives the complete portable graph only on success.
 * @param Error Identifies the first unsupported export or bad reference.
 * @pre Keep the owned package mounted for the duration of this call.
 * @validation Checks the game thread, package state, editor serialization
 * support, export relationships and archive bounds. Resource adapters
 * validate their own semantic inputs.
 * @return True when every reachable runtime export was serialized.
 * @failure Returns false with Out unchanged. Discard the enclosing Mod
 * build.
 */
bool CompilePackage(UPackage& Package, ModContent::FPortablePackage& Out, FString& Error);
} // namespace Mod::Editor
