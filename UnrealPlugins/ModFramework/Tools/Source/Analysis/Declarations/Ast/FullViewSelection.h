// Copyright (c) 2026 Nelaric Contributors
/** @file FullViewSelection.h
 * @brief Selects API views from the resolved declarations.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Ast/ClangLibrary.h"
#include "Analysis/Declarations/Ast/FullView.h"
#include "Analysis/Declarations/Generation/APIExport.h"
#include "Analysis/Declarations/Generation/GenerationModel.h"

#include <clang-c/Index.h>
#include <map>
#include <set>
#include <string>

namespace Mod::HeaderTool
{
/// Selects API views from the resolved declarations.
class FullViewSelection
{
public:
	/** @brief Records additional public members requested by a full-view export.
	 * @param Model Model supplied for the current operation.
	 * @param Clang Loaded libclang interface for the current analysis.
	 * @param Method Method supplied for the current operation.
	 * @param Exported Exported supplied for the current operation.
	 * @param FullViews Full views supplied for the current operation.
	 */
	static void SelectFullViews(GenerationModel& Model, ClangLibrary& Clang, CXCursor Method, const APIExport& Exported,
	                            std::map<std::string, FullView>& FullViews);

private:
	/** @brief Handles member key for the full view selection.
	 * @param Clang Loaded libclang interface for the current analysis.
	 * @param Method Method supplied for the current operation.
	 * @return Text result for member key.
	 */
	static std::string MemberKey(ClangLibrary& Clang, CXCursor Method);
	/** @brief Collects the public members for the full view selection.
	 * @param Clang Loaded libclang interface for the current analysis.
	 * @param Record Record supplied for the current operation.
	 * @param Members Members supplied for the current operation.
	 * @param Visited Visited supplied for the current operation.
	 */
	static void CollectPublicMembers(ClangLibrary& Clang, CXCursor Record, std::map<std::string, CXCursor>& Members,
	                                 std::set<std::string>& Visited);
};
} // namespace Mod::HeaderTool
