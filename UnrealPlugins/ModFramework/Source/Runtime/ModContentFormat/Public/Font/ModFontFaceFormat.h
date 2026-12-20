// Copyright (c) 2026 Nelaric Contributors
/** @file ModFontFaceFormat.h
 * @brief Defines the embedded source of an external UE font face.
 */
#pragma once

#include "ModPortableContent.h"

/// Native Slate font resources with no author-side file paths.
namespace ModContent::FontFace
{
/// External font data bound to one native FontFace export.
inline constexpr TCHAR Kind[] = TEXT("FontFace");
/// One loading policy byte followed by the file payload.
inline constexpr uint32 Version = 1;

/// Inline faces use the ordinary UObject serializer and have no slot.
enum class EPolicy : uint8
{
	/// Slate loads the serialized font and optional glyph geometry on demand.
	LazyLoad,
	/// FreeType reads the original font at file offset zero.
	Stream
};

/** @brief Checks Slate's serialized face data, including optional geometry.
 * @param File Inline data or the full lazy-loaded file.
 * @return True if all serialized arrays fit and reference valid ranges.
 */
MODCONTENTFORMAT_API bool ValidateData(TConstArrayView<uint8> File);

/** @brief Validates a face and borrows its complete .ufont payload.
 * @param Slot Resource from the owning font export.
 * @param OutFile Receives a view valid for the lifetime of the slot input.
 * @return True for a bounded font file matching its loading policy.
 */
MODCONTENTFORMAT_API bool ReadFile(const FResourceSlot& Slot, TConstArrayView<uint8>& OutFile);

/** @brief Enumerates native font files under the owning plugin's Content root.
 * @param Content Graph with verified resource owners and relocations.
 * @param Visit Receives the relative path and borrowed file data.
 * @param Error Receives a diagnostic for invalid or conflicting files.
 * @return True when every file is valid and accepted by the visitor.
 */
MODCONTENTFORMAT_API bool VisitFiles(const FPortableContent& Content,
                                     TFunctionRef<bool(FString, TConstArrayView<uint8>)> Visit, FString& Error);
} // namespace ModContent::FontFace
