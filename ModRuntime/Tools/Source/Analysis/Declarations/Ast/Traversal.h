// Copyright (c) 2026 Nelaric Contributors
/** @file Traversal.h
 * @brief Walks libclang declarations within the selected analysis scope.
 * @details Part of ModTool's declaration analysis.
 */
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
	/// Loaded libclang interface for the current analysis.
	ClangLibrary& Clang;
	/// Records the tu selected for the traversal.
	CXTranslationUnit Tu;
	/// Lookup table for source paths maintained by the traversal.
	const std::map<std::string, std::filesystem::path>& SourcePaths;
	/// Records the progress selected for the traversal.
	Tools::BuildProgress& Progress;
	/// Records the unit name selected for the traversal.
	const std::string& UnitName;
	/// Lookup table for methods maintained by the traversal.
	std::map<std::string, std::vector<CXCursor>> Methods;
	/** @brief Class declarations, including forwards. Cursors borrow this unit
	 * until binding finishes.
	 */
	std::map<std::string, std::vector<CXCursor>> Records;
	/// Lookup table for export expansions maintained by the traversal.
	std::map<std::string, std::vector<CXCursor>> ExportExpansions;
	/// Lookup table for macros maintained by the traversal.
	std::map<std::string, std::string> Macros;
	/// Records the error selected for the traversal.
	std::exception_ptr Error;
	/// Records the visited selected for the traversal.
	std::size_t Visited = 0;

	/** @brief Returns the visit associated with the traversal.
	 * @param Cursor Cursor from the translation unit being examined.
	 * @param Data Cx client data supplied to the traversal.
	 * @return Cx child visit result result for visit.
	 */
	static CXChildVisitResult Visit(CXCursor Cursor, CXCursor, CXClientData Data);
};
} // namespace Mod::HeaderTool
