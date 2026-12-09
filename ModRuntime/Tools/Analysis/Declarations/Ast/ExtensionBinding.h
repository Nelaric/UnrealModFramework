// Copyright (c) 2026 Nelaric Contributors
/** @file ExtensionBinding.h */
#pragma once

#include "Analysis/Declarations/Ast/ClangLibrary.h"
#include "Analysis/Declarations/Ast/Source.h"
#include "Analysis/Declarations/Generation/Extension.h"

namespace Mod::HeaderTool
{
void BindExtension(GenerationModel& Model, ClangLibrary& Clang, const Source& Source, ExportMacro Macro,
                   CXCursor Member);
}
