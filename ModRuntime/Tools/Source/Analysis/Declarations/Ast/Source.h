// Copyright (c) 2026 Nelaric Contributors
/** @file Source.h
 * @brief Carries one source input through declaration analysis.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Ast/ClangLibrary.h"
#include "Analysis/Declarations/Scan/ExportMacro.h"

#include <clang-c/Index.h>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

/// Holds physical source bytes and conditional spans for one AST file.
struct Source
{
	/// A half-open byte range within the original source.
	struct Range
	{
		/// Records the begin selected for the range.
		std::size_t Begin;
		/// Records the end selected for the range.
		std::size_t End;
	};

	/** @brief Initializes a source for libclang declaration analysis.
	 * @param Clang Loaded libclang interface for the current analysis.
	 * @param Tu Tu supplied for the current operation.
	 * @param File Location used for the file.
	 * @param Path Filesystem path supplied as path for the source.
	 */
	Source(ClangLibrary& Clang, CXTranslationUnit Tu, CXFile File, const fs::path& Path);
	/** @brief Recovers a marker's original spelling for an active Clang expansion.
	 * @param Clang Loaded libclang interface for the current analysis.
	 * @param Expansion Expansion supplied for the current operation.
	 * @return The macro, if available.
	 */
	std::optional<ExportMacro> ReadMacro(ClangLibrary& Clang, CXCursor Expansion) const;

	/** @brief Tests an expansion offset against the editor-only spans of this
	 * AST file.
	 * @param ByteOffset Physical byte offset in the source buffer.
	 * @return True only for a position in an excluded span.
	 */
	bool IsEditorOnly(std::size_t ByteOffset) const;

	/// Filesystem location for path used by the source.
	fs::path Path;
	/// Text reported to the consumer of the source.
	std::string Text;
	/// Records the text without conditional directives selected for the source.
	std::string TextWithoutConditionalDirectives;
	/// Collection of conditional groups tracked by the source.
	std::vector<Range> ConditionalGroups;

private:
	/** @brief Handles mask conditional directives for the source.
	 * @param Clang Loaded libclang interface for the current analysis.
	 * @param Tu Tu supplied for the current operation.
	 */
	void MaskConditionalDirectives(ClangLibrary& Clang, CXTranslationUnit Tu);
	/** @brief Returns the offset associated with the source.
	 * @param Clang Loaded libclang interface for the current analysis.
	 * @param Location Location supplied for the current operation.
	 * @return The offset, if available.
	 */
	std::optional<std::size_t> Offset(ClangLibrary& Clang, CXSourceLocation Location) const;
	/** @brief Handles offsets for the source.
	 * @param Clang Loaded libclang interface for the current analysis.
	 * @param Extent Extent supplied for the current operation.
	 * @return The offsets, if available.
	 */
	std::optional<Range> Offsets(ClangLibrary& Clang, CXSourceRange Extent) const;

	/// Filesystem location for file used by the source.
	CXFile File;
	/// Collection of editor only ranges tracked by the source.
	std::vector<Range> EditorOnlyRanges;
};
} // namespace Mod::HeaderTool
