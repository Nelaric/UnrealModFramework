// Copyright (c) 2026 Nelaric Contributors
/** @file TypeResolution.h */
#pragma once

#include "Analysis/Declarations/Ast/ClangLibrary.h"
#include "Analysis/Declarations/Ast/EngineHeader.h"
#include "Analysis/Declarations/Generation/API.h"
#include "Analysis/Declarations/Generation/APIType.h"
#include "Analysis/Declarations/Generation/GenerationInput.h"
#include "Analysis/Declarations/Generation/GenerationModel.h"
#include "Analysis/Declarations/Generation/ModuleInput.h"
#include "Analysis/Declarations/Generation/ResolvedType.h"
#include "Analysis/Declarations/Scan/ExportMacro.h"

#include <clang-c/Index.h>
#include <filesystem>
#include <set>
#include <string>
#include <string_view>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

class TypeResolution
{
public:
	/// Resolves the owning module or returns null for external source files.
	static const ModuleInput* OwnerModule(const GenerationInput& Input, const fs::path& File);
	/// Records the declaration and stable type identity in the shared model.
	static ResolvedType& ResolveRecord(GenerationModel& Model, ClangLibrary& Clang, CXCursor Record,
	                                   const ExportMacro& Macro, const std::string& ExportModule = {},
	                                   std::string_view DeclaredScope = {});
	static TypeIdentity DiscoverIdentity(GenerationModel& Model, ClangLibrary& Clang, CXCursor Record,
	                                     const ExportMacro& Macro, const fs::path& File, std::string_view Module,
	                                     std::string_view Scope, bool bEngine);
	static std::string InferExportScope(ClangLibrary& Clang, CXCursor Record, const ExportMacro& Macro);
	static APIType ResolveType(GenerationModel& Model, ClangLibrary& Clang, CXType Type, const API& API, bool bInput);

private:
	static bool IsUObject(ClangLibrary& Clang, CXCursor Record, std::set<std::string>& Visited,
	                      std::string_view BaseName = "UObject");
	static EngineHeader FindEngineHeader(const GenerationInput& Input, const fs::path& File);
};
} // namespace Mod::HeaderTool
