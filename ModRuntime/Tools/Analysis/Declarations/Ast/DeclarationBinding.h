// Copyright (c) 2026 Nelaric Contributors
/** @file DeclarationBinding.h */
#pragma once

#include "Analysis/Declarations/Ast/ClangLibrary.h"
#include "Analysis/Declarations/Ast/Source.h"
#include "Analysis/Declarations/Generation/API.h"
#include "Analysis/Declarations/Generation/GenerationModel.h"
#include "Analysis/Declarations/Scan/ExportMacro.h"

#include <clang-c/Index.h>
#include <cstddef>
#include <string>
#include <string_view>

namespace Mod::HeaderTool
{
class DeclarationBinding
{
public:
	static void BindSignature(GenerationModel& Model, ClangLibrary& Clang, CXCursor Method, API& API);
	static API Bind(GenerationModel& Model, ClangLibrary& Clang, ExportMacro Macro, const Source& Source,
	                CXCursor Method);

	static bool CheckGap(const ExportMacro& Macro, const Source& Source, std::size_t DeclarationBegin);

private:
	static std::string Field(const ExportMacro& Macro, std::string_view Name);
};
} // namespace Mod::HeaderTool
