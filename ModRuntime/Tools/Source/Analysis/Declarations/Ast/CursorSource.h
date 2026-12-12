// Copyright (c) 2026 Nelaric Contributors
/** @file CursorSource.h
 * @brief Resolves libclang cursor identities and authored locations.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Ast/ClangLibrary.h"
#include "Analysis/Declarations/Scan/ExportMacro.h"

#include <clang-c/Index.h>
#include <filesystem>
#include <string>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

/// Expansion position used to match an AST declaration to its source.
struct CursorPosition
{
	/// Normalized source path. Empty if libclang reports no file.
	fs::path File;
	/// Byte offset from the start of File, as reported by libclang.
	unsigned Offset = 0;
};

/// Resolves libclang cursor identities and authored locations.
class CursorSource
{
public:
	/** @brief Produces the normalized source-path key used by AST indexes.
	 * @param Path Filesystem path supplied as path for the cursor source.
	 * @return Text result for key.
	 */
	static std::string Key(const fs::path& Path);
	/** @brief Converts an expansion location to a source path and byte offset.
	 * @param Clang Loaded libclang interface for the current analysis.
	 * @param Source libclang location whose macro expansion is examined.
	 * @param bResolvePath Whether to resolve symlinks in the source path.
	 * @return Source path and offset, with an empty path if no file exists.
	 */
	static CursorPosition ReadExpansionPosition(const ClangLibrary& Clang, CXSourceLocation Source,
	                                            bool bResolvePath = false);
	/** @brief Returns the qualified name associated with the cursor source.
	 * @param Clang Loaded libclang interface for the current analysis.
	 * @param Cursor Cursor from the translation unit being examined.
	 * @return Text result for qualified name.
	 */
	static std::string QualifiedName(const ClangLibrary& Clang, CXCursor Cursor);
	/** @brief Handles fail for the cursor source.
	 * @param Macro Macro supplied for the current operation.
	 * @param Reason Reason supplied for the current operation.
	 */
	[[noreturn]] static void Fail(const ExportMacro& Macro, const std::string& Reason);
};
} // namespace Mod::HeaderTool
