// Copyright (c) 2026 Nelaric Contributors
/** @file CursorSource.h
 * @brief Resolves libclang cursor identities and authored locations.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Ast/ClangLibrary.h"
#include "Analysis/Declarations/Ast/Location.h"
#include "Analysis/Declarations/Scan/ExportMacro.h"

#include <clang-c/Index.h>
#include <filesystem>
#include <string>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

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
	 * @param Source Source supplied for the current operation.
	 * @param bResolvePath Location used for the resolve.
	 * @return Location result for location.
	 */
	static Location ReadLocation(const ClangLibrary& Clang, CXSourceLocation Source, bool bResolvePath = false);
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
