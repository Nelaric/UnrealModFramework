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
	static CompileCommand LoadCompileCommand(const Clang& Clang, const SourceRequest& Request);
};
} // namespace Mod::SourceTool
