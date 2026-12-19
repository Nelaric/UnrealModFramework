// Copyright (c) 2026 Nelaric Contributors
/** @file ModSlotValidation.h
 * @brief Binds resource slots to ModContentFormat export protocols.
 */
#pragma once

#include "CoreMinimal.h"

/// Portable content validation shared by encoder and decoder.
namespace ModContent
{
struct FPortableContent;

/** @brief Checks each native resource marker against its owning class.
 * @param Content Structurally validated package graph.
 * @param Error Receives the owning package and export on failure.
 * @pre All object references and fixups are valid and non-overlapping.
 * @validation Checks native serialization layout around the marker.
 * The property reader checks scalar slots in tagged property streams.
 * Resource builders validate each complete input before encoding it.
 * @return True for well-formed layouts. Leaves the graph unchanged.
 */
bool ValidateSlots(const FPortableContent& Content, FString& Error);
} // namespace ModContent
