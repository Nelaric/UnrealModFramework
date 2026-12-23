// Copyright (c) 2026 Nelaric Contributors
/** @file ModAnimationValidation.h
 * @brief Verifies animation codec bindings before the native loader sees a
 * sequence.
 */
#pragma once

#include "Properties/ModPropertyValidator.h"

/// Validation shared by the author and player for animation resource owners.
namespace ModContent::AnimWire
{
/** @brief Checks the compression settings and archive suffix referenced by a
 * sequence.
 * @param Package Validated symbol tables containing the sequence and its
 * private settings.
 * @param Export Exact AnimSequence export to inspect.
 * @param Slot Owned animation input, whose samples are validated by the
 * resource builder.
 * @param Spans Checked top-level tagged properties of Export.
 * @param Error Receives a diagnostic on rejection.
 * @pre The graph validator has checked index, offset and relocation bounds.
 * @return True if the native loader can resolve the expected codecs in
 * preload order.
 */
bool ValidateAnimationLayout(const FPortablePackage& Package, const FPortableExport& Export, const FResourceSlot& Slot,
                             TConstArrayView<FPropertySpan> Spans, FString& Error);
} // namespace ModContent::AnimWire
