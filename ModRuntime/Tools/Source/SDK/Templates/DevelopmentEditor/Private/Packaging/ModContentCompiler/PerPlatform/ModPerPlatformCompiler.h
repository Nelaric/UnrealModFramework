// Copyright (c) 2026 Nelaric Contributors
/** @file ModPerPlatformCompiler.h
 * @brief Defers platform value selection until export materialization.
 */
#pragma once

#include "ModPortableContent.h"

class FStructProperty;

/// Export ranges captured before resources replace native property spans.
namespace Mod::Editor
{
/// One reflected scalar or contiguous scalar array in a single scope.
struct FPlatformPropertyRange
{
	/// Property from the migrated object, valid only during compilation.
	const FStructProperty* Property = nullptr;
	/// First byte of the cooked value or array elements.
	int32 Start = 0;
	/// One past the last byte, or INDEX_NONE until the scope closes.
	int32 End = INDEX_NONE;
};

/** @brief Recognizes UE's per-platform scalar override protocols.
 * @param Property Loaded reflected property on the game thread.
 * @return True for a supported fixed-width per-platform value.
 */
bool IsPlatformProperty(const FStructProperty& Property);

/** @brief Compacts platform alternatives after property lengths are patched.
 * @param Owner Fully loaded export with valid property storage.
 * @param Ranges Ordered spans measured while serializing Owner.
 * @param Export Serialized object to compact in place.
 * @param Package Receives alternatives for each new resource marker.
 * @param RemainingBytes Remaining per-package allocation budget.
 * @param Error Diagnostic for values that cannot be matched to a source.
 * @pre Call on the game thread with an export and package from the same
 * compilation.
 * @validation Checks scope boundaries, serialized scalar values and
 * relocation positions.
 * @return True if the stream is ready for graph validation.
 * @failure Discard the entire package, including any slots already added.
 */
bool CompilePlatformProperties(const UObject& Owner, TConstArrayView<FPlatformPropertyRange> Ranges,
                               ModContent::FPortableExport& Export, ModContent::FPortablePackage& Package,
                               int64& RemainingBytes, FString& Error);
} // namespace Mod::Editor
