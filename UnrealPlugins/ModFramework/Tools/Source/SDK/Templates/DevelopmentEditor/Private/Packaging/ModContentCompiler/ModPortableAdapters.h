// Copyright (c) 2026 Nelaric Contributors
/** @file ModPortableAdapters.h
 * @brief Selects portable asset compilers before normal serialization.
 */
#pragma once

#include "ModPortableContent.h"

/// Serialization adapters for the standalone author SDK.
namespace Mod::Editor
{
/** @brief Emits common state and resource markers for specialized assets.
 * @param Object Object in the migrated graph.
 * @param Properties Archive capturing symbols and object properties.
 * @param AddResource Records an ordered relocation at the current position.
 * @param bHandled True when the adapter handled the entire export.
 * @param Error Receives a blocking diagnostic on failure.
 * @return True to continue. If bHandled is false, the caller must still
 * serialize the object.
 */
bool TrySerializePortableResource(UObject& Object, FArchive& Properties,
                                  TFunctionRef<bool(ModContent::FResourceSlot&&)> AddResource, bool& bHandled,
                                  FString& Error);
} // namespace Mod::Editor
