// Copyright (c) 2026 Nelaric Contributors
/** @file Traversal.h */
#pragma once

#include "Common/Process/BuildProgress.h"
#include "Analysis/Declarations/Ast/ClangLibrary.h"

#include <clang-c/Index.h>
#include <cstddef>
#include <exception>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace Mod::HeaderTool
{
/// Accumulates facts and errors local to one libclang AST traversal.
struct Traversal
{
	ClangLibrary& Clang;
	CXTranslationUnit Tu;
	const std::map<std::string, std::filesystem::path>& SourcePaths;
	Tools::BuildProgress& Progress;
	const std::string& UnitName;
	std::map<std::string, std::vector<CXCursor>> Methods;
	std::map<std::string, std::vector<CXCursor>> ExportExpansions;
	std::map<std::string, std::string> Macros;
	std::exception_ptr Error;
	std::size_t Visited = 0;

	static CXChildVisitResult Visit(CXCursor Cursor, CXCursor, CXClientData Data);
};
} // namespace Mod::HeaderTool
