// Copyright (c) 2026 Nelaric Contributors
/** @file CompilationDatabase.h
 * @brief Loads compiler actions used by Hook analysis.
 * @details Part of ModTool's Hook analysis.
 */
#pragma once

#include "Analysis/Hooks/Rewrite/SourceRequest.h"
#include "Analysis/Hooks/Clang/Clang.h"
#include "Analysis/Hooks/Clang/CompileCommand.h"

namespace Mod::SourceTool
{
/// Loads compiler actions used by Hook analysis.
class CompilationDatabase
{
public:
	/** @brief Resolves the compile command used to analyze a requested source.
	 * @param Clang Loaded libclang interface for the current analysis.
	 * @param Request Inputs already selected for this operation.
	 * @return Compile command result for load compile command.
	 */
	static CompileCommand LoadCompileCommand(const Clang& Clang, const SourceRequest& Request);
};
} // namespace Mod::SourceTool
