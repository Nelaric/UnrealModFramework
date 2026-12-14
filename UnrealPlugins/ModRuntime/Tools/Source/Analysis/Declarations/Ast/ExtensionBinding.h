// Copyright (c) 2026 Nelaric Contributors
/** @file ExtensionBinding.h
 * @brief Binds active extension declarations to their generated adapters.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Ast/ClangLibrary.h"
#include "Analysis/Declarations/Ast/Source.h"
#include "Analysis/Declarations/Generation/Extension.h"

namespace Mod::HeaderTool
{
/** @brief Adds an active Hook or Event declaration to the generation model.
 * @param Model Model supplied for the current operation.
 * @param Clang Loaded libclang interface for the current analysis.
 * @param Source Source supplied for the current operation.
 * @param Macro Macro supplied for the current operation.
 * @param Member Member supplied for the current operation.
 */
void BindExtension(GenerationModel& Model, ClangLibrary& Clang, const Source& Source, ExportMacro Macro,
                   CXCursor Member);
} // namespace Mod::HeaderTool
