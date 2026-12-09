// Copyright (c) 2026 Nelaric Contributors
/** @file TranslationUnitParser.h */
#pragma once

#include "Analysis/ClangTranslationUnit.h"
#include "Analysis/Hooks/Clang/Clang.h"
#include "Analysis/Hooks/Clang/CompileCommand.h"

#include <clang-c/Index.h>
#include <filesystem>

namespace Mod::SourceTool
{
namespace fs = std::filesystem;

class TranslationUnitParser
{
public:
	static Tools::ClangTranslationUnit ParseUnit(const Clang& Clang, const CompileCommand& Command,
	                                             const fs::path& Source);
};
} // namespace Mod::SourceTool
