// Copyright (c) 2026 Nelaric Contributors
/** @file CompilationDatabase.h */
#pragma once

#include "Analysis/Hooks/Rewrite/SourceRequest.h"
#include "Analysis/Hooks/Clang/Clang.h"
#include "Analysis/Hooks/Clang/CompileCommand.h"

namespace Mod::SourceTool
{
class CompilationDatabase
{
public:
	/// Resolves the compile command used to analyze a requested source.
	static CompileCommand LoadCompileCommand(const Clang& Clang, const SourceRequest& Request);
};
} // namespace Mod::SourceTool
