// Copyright (c) 2026 Nelaric Contributors
/** @file FullViewSelection.h */
#pragma once

#include "Analysis/Declarations/Ast/ClangLibrary.h"
#include "Analysis/Declarations/Ast/FullView.h"
#include "Analysis/Declarations/Generation/API.h"
#include "Analysis/Declarations/Generation/GenerationModel.h"

#include <clang-c/Index.h>
#include <map>
#include <set>
#include <string>

namespace Mod::HeaderTool
{
class FullViewSelection
{
public:
	/// Records additional public members requested by a full-view export.
	static void SelectFullViews(GenerationModel& Model, ClangLibrary& Clang, CXCursor Method, const API& Exported,
	                            std::map<std::string, FullView>& FullViews);

private:
	static std::string MemberKey(ClangLibrary& Clang, CXCursor Method);
	static void CollectPublicMembers(ClangLibrary& Clang, CXCursor Record, std::map<std::string, CXCursor>& Members,
	                                 std::set<std::string>& Visited);
};
} // namespace Mod::HeaderTool
