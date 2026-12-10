// Copyright (c) 2026 Nelaric Contributors
/** @file CursorSource.h */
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

class CursorSource
{
public:
	/// Produces the normalized source-path key used by AST indexes.
	static std::string Key(const fs::path& Path);
	/// Converts an expansion location to a source path and byte offset.
	static Location ReadLocation(const ClangLibrary& Clang, CXSourceLocation Source, bool bResolvePath = false);
	static std::string QualifiedName(const ClangLibrary& Clang, CXCursor Cursor);
	[[noreturn]] static void Fail(const ExportMacro& Macro, const std::string& Reason);
};
} // namespace Mod::HeaderTool
